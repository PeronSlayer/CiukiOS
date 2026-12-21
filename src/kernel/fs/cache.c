#include <ciuki/system_settings.h>
/* SPDX-License-Identifier: GPL-2.0-only */
#include "cache.h"
static void read_hit(void)
{
    const struct vfs_request *r=fs_request_current();
    if(r && r->read_evidence && r->read_evidence->hits<UINT32_MAX)r->read_evidence->hits++;
}
static unsigned cache_dirty_age(void)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    return p && p->role == 1 ? 500u : p && p->role == 2 ? 2000u : CACHE_DIRTY_AGE_MS;
}
static unsigned cache_read_limit(void)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    return !p ? CACHE_PREFETCH_MAX : !p->read_ahead ? 0 : 8192u << p->read_ahead;
}

#include <ciuki/reclaim.h>
#ifndef FS_HOST
#include <ciuki/ledger.h>
#include <ciuki/timing.h>
#include <ciuki/cpu.h>
static void cache_claim(void *p, enum mm_owner owner) { if (p) mm_claim(V2P(p),1,owner); }
static void cache_unclaim(void *p, enum mm_owner owner) { if (p) mm_release(V2P(p),1,owner); }
#else
#include <ciuki/ledger.h>
#pragma weak ledger_page_pinned
#pragma weak ledger_snapshot
#pragma weak ledger_pressure
static void cache_claim(void *p, enum mm_owner owner) { (void)p; (void)owner; }
static void cache_unclaim(void *p, enum mm_owner owner) { (void)p; (void)owner; }
#endif
/* Optional in the standalone F1 host model; attributes a successful physical
 * read to the native caller (or the child it is preparing), never a global delta. */
void proc_launch_disk_read(uint32_t bytes);
#pragma weak proc_launch_disk_read
extern bool file_read_cancelled(void) __attribute__((weak));
extern bool ledger_pin_transition(void) __attribute__((weak));

/* f4-04 page layouts (docs/design/f4-acceptance.md, "## f4-04"). Data pages
 * hold only media bytes: a page is two 2048-byte halves and a half is four
 * 512-byte slots or one 2048-byte slot. Descriptors (struct cache_block) are
 * packed into descriptor pages carved from the same byte budget, the first
 * page header living inside struct block_cache. Adaptive growth uses the same
 * layout; attaching a 2048-byte device only converts halves in place. */
#define HALF 2048u
#define SLOTS_512 4u
_Static_assert(sizeof(struct cache_page) <= 4096, "cache page header");
#define PAGES_PER_META ((4096u - (unsigned)offsetof(struct cache_meta, pages)) / (unsigned)sizeof(struct cache_page))
_Static_assert(PAGES_PER_META >= 1, "descriptor page");
#ifdef __i386__
/* Reservation pins and per-image ordering still retain F1's >=13440 slots
 * in the default budget (eight headers per descriptor page on i686). */
_Static_assert(PAGES_PER_META >= 8, "i686 descriptor density");
#endif

static unsigned cls(const struct cache_block *b) { return b->capacity >= 2048 ? 1u : 0u; }
/* The 128 sectors of one aligned 64 KiB run take distinct buckets (the run
 * index is mixed in as a constant within the run); runs, and two devices'
 * equal LBAs, are scattered by multiplicative mixing, so files placed at
 * LBAs that differ by a power of two do not share chains. Any mask works. */
static uint32_t bucket(const struct block_cache *c, struct blkdev *d, uint64_t lba) {
    uint64_t run=lba>>7;
    uint32_t mix=((uint32_t)run^(uint32_t)(run>>32)^(uint32_t)((uintptr_t)d>>4))*0x9e3779b1u;
    return ((uint32_t)lba^(mix>>7<<7)^(mix>>16)) & c->hash_mask;
}
#define HASH_PER_PAGE (4096u/(unsigned)sizeof(struct cache_block *))
static struct cache_block **slot(struct block_cache *c, uint32_t h) {
    return c->hash_pages ? &c->hash_dir[h/HASH_PER_PAGE][h%HASH_PER_PAGE] : &c->hash_inline[h];
}
uint32_t cache_hash_buckets(const struct block_cache *c) { return c->hash_mask+1; }
struct cache_block **cache_hash_bucket(struct block_cache *c, uint32_t index) {
    return index<=c->hash_mask ? slot(c,index) : 0;
}
static uint32_t total_pages(const struct block_cache *c) {
    return c->data_pages+c->meta_pages+c->workspace_pages+c->writeback_pages;
}
static bool page_pinned(void *p) {
#ifdef FS_HOST
    return ledger_page_pinned && ledger_page_pinned((uint32_t)((uintptr_t)p>>12));
#else
    return ledger_page_pinned(V2P(p)>>12);
#endif
}
static void prefetch_finish(struct block_cache *c, struct cache_block *b, bool use) {
    if (!b->speculative) return;
    struct cache_stream *s=b->prefetch_owner;
    use=use && b->prefetch_generation==s->generation;
    if (use) { s->useful+=b->sector_size; c->prefetch_useful+=b->sector_size; }
    else { s->wasted+=b->sector_size; c->prefetch_wasted+=b->sector_size; }
    c->speculative_bytes-=b->sector_size; s->resident-=b->sector_size;
    b->speculative=false; b->io_error=0;
}
static struct cache_device *device(struct block_cache *c, struct blkdev *d) {
    for (unsigned i=0;i<CACHE_DEVICES;i++) if (c->devices[i].dev==d) return &c->devices[i];
    for (unsigned i=0;i<CACHE_DEVICES;i++) if (!c->devices[i].dev) {
        if (c->device_epoch==UINT32_MAX) return 0;
        c->devices[i].dev=d; c->devices[i].generation=d->media_generation; c->devices[i].epoch=++c->device_epoch; return &c->devices[i];
    }
    return 0;
}
static bool current(struct cache_device *s, struct blkdev *d, uint32_t epoch, uint32_t generation) {
    return s && s->dev==d && s->epoch==epoch && s->generation==generation &&
        d->media_generation==generation && !d->quarantined;
}
static int remember(struct block_cache *c, struct blkdev *d, int e) {
    if (!fs_error_device(e)) return e;
    struct cache_device *s=device(c,d);
    if (s && e && !s->error) s->error=e;
    return e;
}
/* fx-dosclose round 2: write faults as Windows 98 (docs/design/fat-metadata-
 * write-behind.md "Write faults after round 2"). A disk read/write error met
 * during normal Windows 98 operation sets a flag that runs real-mode ScanDisk
 * with a surface scan at the next start (Windows 98 Resource Kit ch. 10,
 * wrkc10_1.htm, paraphrased; the flag is FAT[1] HrdErrBitMask,
 * wrkc10_6.htm "Hard Sector Error", Microsoft FAT specification); the volume
 * keeps working. MS-DOS likewise reports a failed buffer write and then
 * leaves the buffer "free (lost)" (MS-DOS 4.0 BUF.ASM). A device whose file
 * system registered its mark therefore keeps no sticky error for an I/O
 * failure of a write or flush: the debt stays and is retried, the mark is
 * made durable before anything past the failure is written, and a sector
 * that still fails on its CACHE_WRITE_ATTEMPTS-th write is abandoned. Write
 * protection, quarantine, media change and a failed mark stay sticky. */
static bool fault_recoverable(struct cache_device *s, struct blkdev *d, int e, uint32_t epoch, uint32_t generation) {
    return s && s->recoverable && !s->error && e==-FS_EIO && current(s,d,epoch,generation);
}
/* A recorded fault is the lazy writer's to retry, never a producer's error. */
static int fault_absorb(const struct cache_device *s, int e) {
    return e && fs_error_device(e) && s && !s->error && s->recoverable ? 0 : e;
}
static void fault_patch(const struct cache_fault_mark *m, uint8_t *sector) {
    uint8_t *p=sector+m->offset; uint32_t x=0;
    for (unsigned i=0;i<m->bytes;i++) x|=(uint32_t)p[i]<<(8*i);
    x&=~m->clear;
    for (unsigned i=0;i<m->bytes;i++) p[i]=(uint8_t)(x>>(8*i));
}
static void fault_patch_cached(struct cache_block *b, const struct cache_fault_mark *m) {
    fault_patch(m,b->data);
    if (!b->phased) return;
    struct cache_block *p=b->phase;
    for (unsigned i=CACHE_RETIRE;i<CACHE_HINT && p;i++,p=p->hash_next) fault_patch(m,p->data);
}
static struct cache_fill *filling(struct block_cache *, struct blkdev *, uint64_t);
static struct cache_block *find(struct block_cache *, struct blkdev *, uint64_t);
static void clean(struct block_cache *, struct cache_block *);
static void schedule_writeback(struct block_cache *, uint32_t);
/* Cache lock held, batch_busy owned by the caller. Each copy: the disk sector
 * is read, only the mark's bits change, it is written back; then one device
 * flush. A cached copy is held busy meanwhile (no write-back, no admission),
 * and every cached image is patched afterwards, including a copy a reader
 * filled from the disk while the lock was dropped. */
static int fault_mark_write(struct block_cache *c, struct blkdev *d, struct cache_device *s) {
    uint32_t epoch=s->epoch, generation=d->media_generation;
    struct cache_fault_mark m=s->mark;
    uint8_t sector[512];
    int e=0;
    for (unsigned i=0;i<m.copies && !e;i++) {
        struct cache_block *b;
        while (!e && (b=find(c,d,m.lba[i])) && b->busy) e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
        if (e) return e;                       /* nothing written yet */
        if (!current(s,d,epoch,generation)) return -FS_EIO;
        b=find(c,d,m.lba[i]); if (b) b->busy=true;
        fs_lock_drop(&c->lock);
        e=blkdev_request(d,BLK_READ,m.lba[i],1,sector,BLK_BACKGROUND,0);
        if (!e) { fault_patch(&m,sector); e=blkdev_request(d,BLK_WRITE,m.lba[i],1,sector,BLK_BACKGROUND,0); }
        (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
        if (b) { b->busy=false; fs_event_wake(&c->changed); }
        if (!e && !current(s,d,epoch,generation)) e=-FS_EIO;
    }
    if (!e && d->write_cache_state!=BLKDEV_CACHE_DISABLED) {
        fs_lock_drop(&c->lock); e=blkdev_request(d,BLK_FLUSH,0,0,0,BLK_BACKGROUND,0); (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
        if (!e && !current(s,d,epoch,generation)) e=-FS_EIO;
    }
    /* The disk may hold the mark already: patch every cached image, so no
     * later write-back of the sector can clear it again. */
    for (unsigned i=0;i<m.copies;i++) {
        struct cache_block *b;
        while (((b=find(c,d,m.lba[i])) && b->busy) || filling(c,d,m.lba[i])) fs_event_wait(&c->changed,&c->lock);
        if (b) fault_patch_cached(b,&m);
    }
    return e ? (fs_error_device(e) ? e : -FS_EIO) : 0;
}
/* A write or flush failed on a recoverable device (lock held; own_batch: the
 * caller holds batch_busy). The debt stays; later writes of the device go one
 * sector per command (isolate) and wait for the retry deadline in the lazy
 * writer. The first failure makes the mark durable; when that fails the
 * failure becomes sticky as before (no record can carry it to ScanDisk). */
static int fault_record(struct block_cache *c, struct blkdev *d, struct cache_device *s, int e, bool own_batch) {
    s->faults++;
    if (s->attempts<UINT8_MAX) s->attempts++;
    s->isolate=true;
    s->retry_at=fs_now_ms()+cache_dirty_age(); s->retry_wait=true;
    if (!s->marked) {
        uint32_t epoch=s->epoch;
        if (!own_batch) {
            while (c->batch_busy) {
                int w=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
                if (w) { schedule_writeback(c,s->retry_at); return e; }
            }
            c->batch_busy=true;
        }
        int m=s->epoch==epoch ? fault_mark_write(c,d,s) : -FS_EIO;
        if (!own_batch) { c->batch_busy=false; fs_event_wake(&c->changed); }
        if (s->epoch!=epoch || s->dev!=d) return -FS_EIO;
        if (m) {
            if (fs_error_device(m)) { s->recoverable=false; s->retry_wait=false; remember(c,d,e); }
            else schedule_writeback(c,s->retry_at);
            return e;
        }
        s->marked=true;
    }
    schedule_writeback(c,s->retry_at);
    return e;
}
/* The lost change is reported to the descriptions whose change it may hold:
 * accepted after the durable frontier of the first loss, and not after the
 * latest loss (vfs_description_delayed_locked). */
static void fault_loss(struct cache_device *s) {
    if (!s->lost) s->fault_low=s->durable;
    s->lost++; s->faults++; s->fault=-FS_EIO;
    /* The given-up sector's count ends here: the next failing sector gets
     * its own CACHE_WRITE_ATTEMPTS (attempts is the device's current one). */
    s->attempts=0;
    if (s->accepted>s->fault_high) s->fault_high=s->accepted;
}
/* fx-dosclose round 3 (docs/design/fat-metadata-write-behind.md "Round 3:
 * retry policy and lost metadata"): a given-up metadata sector keeps its
 * newer image resident, so the session never re-reads the older disk copy
 * (a stale FAT sector could hand out a cluster twice before ScanDisk). The
 * slot leaves the victim scans, the trim and layout conversion until the
 * file system unmounts (cache_fault_mark(..., 0)), a later write of the
 * sector succeeds (the disk then holds a newer image) or the medium goes
 * (invalidation). File data keeps MS-DOS's lost-buffer rule: its owner was
 * told, a later read sees the disk (MS-DOS 4.0 BUF.ASM). */
static struct cache_device *device_find(struct block_cache *c, struct blkdev *d) {
    if (d) for (unsigned i=0;i<CACHE_DEVICES;i++) if (c->devices[i].dev==d) return &c->devices[i];
    return 0;
}
static uint32_t lost_limit(const struct block_cache *c) {
    uint32_t eighth=c->blocks/8;
    if (!eighth) eighth=1;
    return eighth<CACHE_LOST_RESIDENT ? eighth : CACHE_LOST_RESIDENT;
}
static void lost_release(struct block_cache *c, struct cache_block *b) {
    if (!b->lost) return;
    b->lost=false;
    if (c->lost_resident) c->lost_resident--;
    struct cache_device *s=device_find(c,b->dev);
    if (s && s->resident) s->resident--;
}
/* The write of b is about to be given up. False: b is metadata and the bound
 * is full; the fault stops being recoverable (sticky below, the volume is
 * revoked as before round 2) and b stays dirty. */
static bool fault_resident(struct block_cache *c, struct cache_device *s, struct cache_block *b) {
    if (b->lost || !(b->meta || b->phased || b->ordered_stage>CACHE_DATA)) return true;
    if (c->lost_resident>=lost_limit(c)) {
        s->overflow=true; s->recoverable=false; s->retry_wait=false;
        return false;
    }
    b->lost=true; c->lost_resident++; s->resident++;
    return true;
}
static void fault_abandon(struct block_cache *c, struct cache_device *s, struct cache_block *b) {
    fault_loss(s);
    if (b->phased) b->phase_pending&=(uint16_t)~(1u<<s->ordered_drain);
    else clean(c,b);
    b->io_error=0;
}
/* The failure being handled is the attempt that may give the sector up. */
static bool fault_final(const struct cache_device *s) {
    return s->marked && s->attempts+1u>=CACHE_WRITE_ATTEMPTS;
}
/* fx-t31-ui: a kick only has to end the writer's next wait. The writer
 * captures its wake ticket under the cache lock after clearing
 * writer_kick_pending (cache_writer_wait), and it re-checks
 * cache_writeback_due() before every wait, so a second kick before that wait
 * adds nothing: as before, a kick that lands while the writer is not waiting
 * is consumed by that due check. Only the first kick per wait walks the wait
 * queue (kwait_wake_all: interrupts off over every waiter); the pass's
 * per-dirty-block rescheduling used to wake it for every block (T23 img31c
 * 3ad8ec67: 1,558,309 kicks in 2 s, storage-writer stretch 1788 ms sampled
 * in wait_wake, every task held off while the Quake III setup copied). */
static void kick_writer(struct block_cache *c) {
    __atomic_add_fetch(&c->writer_kicks,1,__ATOMIC_RELAXED);
    if (__atomic_exchange_n(&c->writer_kick_pending,true,__ATOMIC_ACQ_REL)) return;
    __atomic_add_fetch(&c->writer_wakes,1,__ATOMIC_RELAXED);
    fs_event_wake(&c->writer_kick);
}
void cache_writer_kick(struct block_cache *c) {
    if (!c) return;
    __atomic_store_n(&c->writer_requested,true,__ATOMIC_RELEASE);
    kick_writer(c);
}
/* fx-23: a background (idle-class) caller's blocks keep the cold end. */
static bool background_io(void) {
    const struct vfs_request *r=fs_request_current(); return r && r->background;
}
/* All schedule publishers hold cache; the writer's due check is lockless.
 * Future deadlines are found by the writer's bounded poll; only a deadline
 * that is already due kicks it (fx-23). */
static void schedule_writeback(struct block_cache *c, uint32_t due) {
    if (!c->writeback_pending || (int32_t)(due-c->next_writeback)<0)
        __atomic_store_n(&c->next_writeback,due,__ATOMIC_RELEASE);
    __atomic_store_n(&c->writeback_pending,true,__ATOMIC_RELEASE);
    if ((int32_t)(fs_now_ms()-due)>=0) kick_writer(c);
}
static void request_writeback(struct block_cache *c, struct cache_device *s) {
    s->requested=true; schedule_writeback(c,fs_now_ms()); fs_event_wake(&c->changed);
}
/* The C1 dirty-budget threshold is a lazy-writer wakeup, not pressure
 * (fx-integfix11 round 2, lead decision D1 option B, as the Windows 98 VCACHE
 * lazy writer; fat-metadata-write-behind.md "Dirty-budget wakeup versus
 * pressure"). With an ordered batch open, `requested` would make ordered_due
 * take a full checkpoint, one device flush per used phase, at every crossing
 * (with a 2 MiB cache's 256 KiB budget an 8 MiB Save issued 133 device
 * flushes instead of 37). The writer
 * writes the eligible DATA now; the batch checkpoints at its 1 MiB
 * initialized-data, age or explicit boundary, or early under pressure:
 * producers past 2x the budget, readers and reclaim still request it. */
static void budget_wake(struct block_cache *c, struct cache_device *s) {
    if (!s->ordered_pending) { request_writeback(c,s); return; }
    schedule_writeback(c,fs_now_ms()); fs_event_wake(&c->changed);
}
static void lru_unlink(struct block_cache *, struct cache_block *);
static void lru_newest(struct block_cache *, struct cache_block *);
/* Phase images use clean, exclusively pinned slots of the existing data pool.
 * Their hash_next links are private while dev == NULL. They cannot be victims,
 * trimmed or converted, and all phase images count as dirty-credit debt. */
static uint8_t *phase_data(struct cache_block *b, unsigned stage) {
    if (!b->phased || stage==CACHE_HINT) return b->data;
    struct cache_block *p=b->phase;
    for (unsigned i=1;i<stage;i++) p=p->hash_next;
    return p->data;
}
static void phase_release(struct block_cache *c, struct cache_block *b) {
    struct cache_device *s=b->dev && !b->invalid ? device(c,b->dev) : 0;
    if (!b->phased) return;
    while (b->phase) {
        struct cache_block *p=b->phase; b->phase=p->hash_next;
        p->hash_next=0; p->pins=0;
        c->phase_bytes-=512;
        if (s && !b->invalid && s->generation==b->generation && s->phase_bytes>=512) s->phase_bytes-=512;
    }
    b->phase_pending=b->phase_used=0; b->phased=false; b->prepared=false; b->order=0;
}
static void clean(struct block_cache *c, struct cache_block *b) {
    if (b->phased && b->pins && !b->invalid) {
        for (unsigned i=CACHE_RETIRE;i<CACHE_HINT;i++) memcpy(phase_data(b,i),b->data,512);
        b->phase_pending=b->phase_used=0;
    } else phase_release(c,b);
    if (!b->dirty) return;
    /* Invalidation already removed the old generation's accounting. */
    if (!b->invalid) {
        struct cache_device *s=device(c,b->dev);
        if (s) s->dirty_bytes-=b->sector_size;
        c->dirty_bytes-=b->sector_size;
        if (b->pins) {
            if (s) s->reserved_bytes+=b->sector_size;
            c->reserved_bytes+=b->sector_size;
        }
    }
    lru_unlink(c,b); b->dirty=false; b->ordered_stage=0; b->meta=false; lru_newest(c,b);
}
/* Local timed event wait: preserve the port's event sequence handshake, but
 * do not turn a missing writer into an unbounded reader allocation wait. */
static void wait_event(struct block_cache *c, struct fs_event *ev, uint32_t ms) {
    bool writer=ev==&c->writer_kick;
    /* The housekeeping worker owns its bounded deadline. Its explicit
     * publishers do not take the cache mutex, so sample the event before
     * rechecking their retained condition (both sides of registration). */
    if (!writer && fs_request_current()) { (void)fs_event_wait_request(ev,&c->lock,VFS_WAIT_CACHE); return; }
#ifdef FS_HOST
    struct timespec end; clock_gettime(CLOCK_REALTIME,&end);
    end.tv_sec+=ms/1000; end.tv_nsec+=(long)(ms%1000)*1000000;
    if (end.tv_nsec>=1000000000) { end.tv_sec++; end.tv_nsec-=1000000000; }
    uint32_t seq=__atomic_load_n(&ev->sequence,__ATOMIC_ACQUIRE);
    if (writer && __atomic_load_n(&c->writer_requested,__ATOMIC_ACQUIRE)) return;
    fs_lock_drop(&c->lock); pthread_mutex_lock(&ev->mutex);
    while (seq==__atomic_load_n(&ev->sequence,__ATOMIC_ACQUIRE))
        if (pthread_cond_timedwait(&ev->changed,&ev->mutex,&end)) break;
    pthread_mutex_unlock(&ev->mutex); (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
#else
    struct fs_event_ticket t={ev,__atomic_load_n(&ev->sequence,__ATOMIC_ACQUIRE)};
    if (writer && __atomic_load_n(&c->writer_requested,__ATOMIC_ACQUIRE)) return;
    fs_lock_drop(&c->lock);
    kwait_wait_until(&ev->wait,fs_event_changed,&t,deadline_after_ms(ms)); (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
#endif
}
static void wait_changed(struct block_cache *c, uint32_t ms) { wait_event(c,&c->changed,ms); }
/* fx-logonstall (T23 boot 194): one wait for another task's barrier on s.
 * The waiter names the barrier's owner (FS_DEPEND_CACHE), so the kernel
 * lends it the waiter's priority as for a lock or a drive turn (sync.c
 * ksync_depend): a drive turn holder waiting here passes its waiters'
 * priority on to the task that must finish the barrier, and hungtask and
 * the writer_stall record name that task. barrier_run withdraws the edges
 * when the barrier ends. A barrier never waits for a drive turn, a
 * namespace lock or a reservation's pins, so this wait cannot close a
 * cycle through the turn queue. Lock held on entry and return. */
static int barrier_join(struct block_cache *c, struct cache_device *s) {
    fs_depend(s->barrier_owner,s,FS_DEPEND_CACHE);
    int e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
    fs_depend(0,0,0);
    return e;
}
static void scan_service(unsigned *work);
static int barrier(struct block_cache *, struct blkdev *, struct cache_completion *, uint64_t *, bool);
static bool ordered_due(const struct cache_device *s, uint32_t now) {
    return s->ordered_pending && (s->ordered_bytes>=CACHE_ORDERED_BYTES ||
        s->requested || (uint32_t)(now-s->ordered_since)>=cache_dirty_age());
}
static bool stage_ready(const struct cache_device *s, const struct cache_block *b) {
    if (b->phased) return s && s->barrier_active && (b->phase_pending&(1u<<s->ordered_drain));
    return b->ordered_stage<=CACHE_DATA || (s && s->barrier_active && b->ordered_stage<=s->ordered_drain);
}
static void ordered_accept(struct block_cache *c, struct cache_device *s,
                           struct cache_block *b, unsigned stage) {
    if (!s->ordered_pending) {
        s->ordered_pending=true; s->ordered_since=fs_now_ms(); s->ordered_group=b->phased ? s->frontier : b->order;
    }
    s->ordered_used|=(uint16_t)(1u<<stage);
    if (stage>b->ordered_stage) b->ordered_stage=(uint8_t)stage;
    if (stage==CACHE_DATA && s->ordered_bytes<=UINT32_MAX-b->sector_size)
        s->ordered_bytes+=b->sector_size;
    schedule_writeback(c,s->ordered_since+cache_dirty_age());
}
/* Cumulative images: patch only this publication's fields into its phase and
 * every successor. Directory ownership is a whole 32-byte record; nibble
 * merging preserves independent FAT12 entries and FAT32 reserved high bits. */
static unsigned phase_publish(struct cache_block *b, const uint8_t *data, unsigned stage) {
    bool retirement=false;
    if (b->phased) {
        uint8_t *prefix[CACHE_HINT];
        struct cache_block *image=b->phase;
        for (unsigned p=1;p<CACHE_HINT;p++,image=image->hash_next) prefix[p]=image->data;
        for (unsigned off=0;off<512;) {
            unsigned n=(stage==CACHE_RETIRE || stage==CACHE_NAMES || stage==CACHE_DIRECTORY) ? 32 : 1;
            if (memcmp(b->data+off,data+off,n)) for (unsigned p=stage;p<CACHE_HINT;p++) {
                uint8_t *dst=prefix[p]+off;
                /* Retiring a never-published owner must not turn the disk's
                 * 00 terminator into E5 and expose uninitialized later slots. */
                if (stage==CACHE_RETIRE && p<CACHE_DIRECTORY && !dst[0]) continue;
                if (stage==CACHE_RETIRE && p<CACHE_DIRECTORY) retirement=true;
                if (n==32) memcpy(dst,data+off,n);
                else {
                    uint8_t delta=b->data[off]^data[off];
                    uint8_t mask=(uint8_t)((delta&15 ? 15 : 0)|(delta&240 ? 240 : 0));
                    *dst=(uint8_t)((*dst&~mask)|(data[off]&mask));
                }
            }
            off+=n;
        }
        if (stage==CACHE_RETIRE && !retirement) stage=CACHE_DIRECTORY;
        b->phase_pending|=(uint16_t)(1u<<stage);
        b->phase_used|=(uint16_t)(1u<<stage);
    }
    memcpy(b->data,data,b->sector_size); return stage;
}
/* fx-ataerr round 2: a fill that already failed is not joined any more (it
 * stays listed only until its waiters leave): a new reader reads the
 * sectors itself, as Linux reads a buffer or folio that is unlocked and not
 * up to date (fs/buffer.c __bread_slow, mm/filemap.c filemap_read_folio). */
static struct cache_fill *filling(struct block_cache *c, struct blkdev *d, uint64_t lba) {
    unsigned work=0;
    for (struct cache_fill *f=c->fills; f; f=f->next) {
        scan_service(&work);
        if (f->dev==d && lba>=f->lba && lba-f->lba<f->count && !(f->complete && f->error)) return f;
    }
    return 0;
}
static int join_fill(struct block_cache *c, struct cache_fill *f, uint64_t lba, uint32_t count, void *buf) {
    f->waiters++;
    int e=0;
    while (!f->complete && !e) e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
    /* fx-ataerr round 2: sectors inside the fill's completed prefix were
     * read before its error (partial completion, blk_request_partial). */
    if (!e && !(f->error && lba-f->lba+count<=f->done)) e=f->error;
    if (c->refresh) c->refresh(c->refresh_ctx,f->dev);
    struct cache_device *state=device(c,f->dev);
    if (!e && (!state || state->epoch!=f->epoch || f->dev->media_generation!=f->generation || f->dev->quarantined)) e=-FS_EIO;
    if (!e) memcpy(buf,(uint8_t *)f->buffer+(size_t)(lba-f->lba)*f->dev->sector_size,(size_t)count*f->dev->sector_size);
    f->waiters--; fs_event_wake(&c->changed); return e;
}
/* fx-ataerr round 2: join a fill for a reader with these flags. A demand
 * (not read-ahead) reader that waited on a read-ahead fill which failed is
 * told to read the sectors itself (*again), when the medium and the cache
 * epoch are unchanged: Linux's __bread_slow waits for the read-ahead on the
 * locked buffer, then submits its own read when it is not up to date. */
static int join_demand(struct block_cache *c, struct cache_fill *f, uint64_t lba, uint32_t count, void *buf,
                       unsigned flags, bool *again) {
    struct blkdev *d=f->dev;
    bool rahead=f->failfast && !(flags&BLKDEV_FAILFAST);
    uint32_t generation=f->generation, epoch=f->epoch;
    int e=join_fill(c,f,lba,count,buf);
    *again=false;
    if (e==-FS_EIO && rahead && !d->quarantined && d->media_generation==generation) {
        struct cache_device *state=device(c,d);
        *again=state && state->epoch==epoch && !fs_request_check();
    }
    return e;
}
/* Cache lock held on entry/return, absent for transport and sleep. A range
 * reservation also covers sectors for which the tiny cache has no free slot. */
static int read_transport(struct block_cache *c, struct blkdev *d, uint64_t lba, uint32_t count, void *buf,
                          unsigned flags, uint32_t *done) {
    if (done) *done=0;
    struct cache_fill *other=filling(c,d,lba);
    if (other && count<=other->count-(lba-other->lba)) {
        bool again; int e=join_demand(c,other,lba,count,buf,flags,&again);
        if (!again) return e;
    }
    struct cache_device *state=device(c,d);
    if (!state) return -FS_ENOSPC;
    uint32_t generation=d->media_generation, epoch=state->epoch;
    struct cache_fill fill={.next=c->fills,.dev=d,.lba=lba,.count=count,.buffer=buf,.generation=generation,.epoch=epoch,
                            .failfast=(flags&BLKDEV_FAILFAST)!=0};
    c->fills=&fill;
    fs_lock_drop(&c->lock);
    /* fx-ataerr round 2: the completed prefix of a failed read (Linux
     * scsi_io_completion good_bytes); flags carries BLKDEV_FAILFAST. */
    uint32_t completed=0;
    int e=blkdev_request_ex(d,BLK_READ,lba,count,buf,BLK_DEMAND,0,flags,&completed);
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    state=device(c,d);
    bool stale=!state || state->epoch!=epoch || d->media_generation!=generation || d->quarantined;
    if (!e && stale) e=-FS_EIO;
    if (e && (stale || completed>=count)) completed=0;
    if (!e && proc_launch_disk_read) proc_launch_disk_read(count*d->sector_size);
    fill.error=e; fill.done=e ? completed : count; fill.complete=true; fs_event_wake(&c->changed);
    if (done) *done=fill.done;
    while (fill.waiters) fs_event_wait(&c->changed,&c->lock);
    unsigned work=0;
    struct cache_fill **at=&c->fills;
    while (*at!=&fill) { scan_service(&work); at=&(*at)->next; }
    *at=fill.next; return e;
}
/* f1-93: a dirty block under write-back holds valid bytes that nobody may
 * change until the write completes (cache_write waits, publication returns
 * EAGAIN): a reader copies them instead of waiting for the device command,
 * as cache_peek already does. A fill (never dirty) is still waited for. */
static bool readable_busy(const struct cache_block *b) {
    return b->busy && b->dirty && !b->invalid && b->dev && b->generation==b->dev->media_generation;
}
static int wait_block(struct block_cache *c, struct cache_block *b) {
    if (b->waiters==255) fs_panic("cache waiters");
    b->waiters++;
    int interrupted=0;
    while (b->busy && !interrupted) interrupted=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
    struct cache_device *owner=b->dirty ? device(c,b->dev) : 0;
    int e=owner ? owner->error : b->speculative ? 0 : b->io_error;
    if (b->invalid || (b->dev && b->generation!=b->dev->media_generation)) e=-FS_EIO;
    b->waiters--; fs_event_wake(&c->changed);
    return interrupted ? interrupted : e;
}
static void unhash(struct block_cache *, struct cache_block *);
/* Caller holds cache lock; reserve the bytes while the transport sleeps.
 * Readers/writers wait on the reservation, invalidation marks it cancelled. */
static int write_block(struct block_cache *c, struct cache_block *b) {
    if (b->busy) { int e=wait_block(c,b); if (e) return e; }
    if (!b->dirty) return 0;
    if (b->phased) return -FS_EBUSY;
    if (c->refresh) c->refresh(c->refresh_ctx,b->dev);
    struct blkdev *d=b->dev;
    struct cache_device *s=device(c,d);
    if (!s) return -FS_ENOSPC;
    if (s->error) return s->error;
    if (!stage_ready(s,b)) return -FS_EBUSY;
    int e=b->generation!=d->media_generation ? -FS_EIO : blkdev_range(d,b->lba,1);
    if (e) return remember(c,d,e);
    uint32_t generation=b->generation, epoch=s->epoch;
    uint32_t since=b->since;
    b->busy=true;
    fs_lock_drop(&c->lock);
    e=blkdev_request(d,BLK_WRITE,b->lba,1,b->data,BLK_BACKGROUND,b->order);
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    if (!e && (b->invalid || generation!=d->media_generation || d->quarantined)) e=-FS_EIO;
    b->busy=false;
    bool fault=e && !b->invalid && fault_recoverable(s,d,e,epoch,generation);
    /* fx-dosclose round 3: no room to keep lost metadata: sticky below. */
    if (fault && fault_final(s) && !fault_resident(c,s,b)) fault=false;
    if (fault && fault_final(s)) { fault_abandon(c,s,b); e=0; fault=false; }   /* fx-dosclose round 2 */
    else if (e) { b->since=since; if (!fault && !b->invalid && generation==d->media_generation) remember(c,d,e); }
    else { clean(c,b); lost_release(c,b); b->io_error=0; c->writes++; }
    if (b->invalid) { clean(c,b); unhash(c,b); b->io_error=e; }
    fs_event_wake(&c->changed);
    return fault ? fault_record(c,d,s,e,false) : e;
}
static void unhash(struct block_cache *c, struct cache_block *b) {
    prefetch_finish(c,b,false);
    lost_release(c,b);
    if (!b->dev) return;
    struct cache_block **p=slot(c,bucket(c,b->dev,b->lba));
    unsigned work=0;
    while (*p && *p!=b) { scan_service(&work); p=&(*p)->hash_next; }
    if (*p) *p=b->hash_next;
    b->hash_next=0; b->dev=0;
}
/* Descriptor pages never move during the cache lifetime. Unlike LRU links,
 * this cursor survives cooperative service, touches and layout conversions.
 * Inspect layout under the cache lock at each visit; never return inactive
 * 512-byte descriptors from a half that now holds one 2048-byte block. */
struct cache_scan { struct cache_meta *meta; unsigned page, slot; bool in_meta; };
static struct cache_block *scan_next(struct block_cache *c, struct cache_scan *scan)
{
    for (;;) {
        struct cache_page *pg;
        if (!scan->in_meta) pg=&c->inline_page;
        else {
            if (!scan->meta) return 0;
            pg=&scan->meta->pages[scan->page];
        }
        if (scan->slot==CACHE_PAGE_SLOTS || !pg->data) {
            scan->slot=0;
            if (!scan->in_meta) { scan->in_meta=true; scan->meta=c->meta; }
            else if (++scan->page==scan->meta->count) { scan->page=0; scan->meta=scan->meta->next; }
            continue;
        }
        unsigned slot=scan->slot++;
        if (pg->layout[slot/SLOTS_512] && slot%SLOTS_512) continue;
        return &pg->b[slot];
    }
}
/* 16 descriptor visits, each <=64 insertion comparisons/moves at 0.25 us,
 * plus device checks <=2 us: <300 us. The 1 ms fs_service clock gate
 * therefore leaves margin below a 2 ms software span. fs_service retains only sleeping
 * filesystem reservations; there is no IRQ-off section or spinlock here. */
static void scan_service(unsigned *work)
{ if (!(++*work & 15u)) fs_service(); }
/* Invalidation retains the sleeping cache reservation while preparing all
 * old blocks, then publishes the device epoch in one constant-time step. */
static struct cache_block *first_block(struct block_cache *c) {
    return c->lru[0].oldest ? c->lru[0].oldest : c->lru[1].oldest;
}
static struct cache_block *next_block(struct block_cache *c, struct cache_block *b) {
    return b->next ? b->next : cls(b)==0 ? c->lru[1].oldest : 0;
}
/* fx-w32write: a slot is on its class's clean LRU or, while dirty, on the
 * class's dirty list (Linux 2.4 buffer cache: BUF_CLEAN/BUF_DIRTY lists and
 * refile_buffer). Unlink before the dirty flag changes, link after. */
static struct cache_lru *lru_of(struct block_cache *c, const struct cache_block *b) {
    return b->dirty ? &c->dirty_lru[cls(b)] : &c->lru[cls(b)];
}
static void lru_unlink(struct block_cache *c, struct cache_block *b) {
    struct cache_lru *l=lru_of(c,b);
    if (b->prev) b->prev->next=b->next; else l->oldest=b->next;
    if (b->next) b->next->prev=b->prev; else l->newest=b->prev;
    b->prev=b->next=0;
    if (b->dirty) c->dirty_moves++;
}
static void lru_newest(struct block_cache *c, struct cache_block *b) {
    struct cache_lru *l=lru_of(c,b);
    b->prev=l->newest; b->next=0;
    if (l->newest) l->newest->next=b; else l->oldest=b;
    l->newest=b;
}
static void lru_oldest(struct block_cache *c, struct cache_block *b) {
    struct cache_lru *l=lru_of(c,b);
    b->next=l->oldest; b->prev=0;
    if (l->oldest) l->oldest->prev=b; else l->newest=b;
    l->oldest=b;
}
/* A dirty slot keeps its place (first dirtied) until it is cleaned; it then
 * becomes the newest clean slot, as a refiled buffer. */
static void mark_dirty(struct block_cache *c, struct cache_block *b) {
    if (b->dirty) return;
    lru_unlink(c,b); b->dirty=true; lru_newest(c,b);
    uint32_t debt=c->dirty_bytes+c->phase_bytes;
    if (debt>c->dirty_peak) c->dirty_peak=debt;
}
static void touch(struct block_cache *c, struct cache_block *b) {
    if (b->dirty || c->lru[cls(b)].newest==b) return;
    lru_unlink(c,b); lru_newest(c,b);
}
/* fx-23 drop-behind: a background hit leaves the block where it is, a
 * background fill goes to the cold end (the first victim). */
static void touch_demand(struct block_cache *c, struct cache_block *b, bool background, bool fill) {
    if (!background) { touch(c,b); return; }
    if (fill && !b->dirty) { lru_unlink(c,b); lru_oldest(c,b); c->background_fills++; }
}
static void half_activate(struct block_cache *c, struct cache_page *pg, unsigned h, unsigned layout, bool oldest_end) {
    unsigned count=layout ? 1 : SLOTS_512, size=layout ? HALF : 512;
    pg->layout[h]=(uint8_t)layout;
    for (unsigned k=0;k<count;k++) {
        struct cache_block *b=&pg->b[h*SLOTS_512+k];
        memset(b,0,sizeof(*b));
        b->data=pg->data+h*HALF+k*size; b->capacity=(uint16_t)size;
        if (oldest_end) lru_oldest(c,b); else lru_newest(c,b);
    }
    c->blocks+=count; c->slots[layout]+=count;
}
/* Drop every slot of one half. Dirty data must already be written back. */
static void half_deactivate(struct block_cache *c, struct cache_page *pg, unsigned h) {
    unsigned layout=pg->layout[h], count=layout ? 1 : SLOTS_512;
    for (unsigned k=0;k<count;k++) {
        struct cache_block *b=&pg->b[h*SLOTS_512+k];
        unhash(c,b); lru_unlink(c,b); b->dirty=false;
    }
    c->blocks-=count; c->slots[layout]-=count;
}
static int convert_half(struct block_cache *c, struct cache_page *pg, unsigned h) {
    if (page_pinned(pg->data)) return -FS_EBUSY;
    /* Never drop the mutex halfway through changing a layout. A dirty
     * write may sleep, so restart the complete half preflight afterwards. */
    for (unsigned k=0;k<SLOTS_512;k++) {
        struct cache_block *b=&pg->b[h*SLOTS_512+k];
        if (b->busy || b->waiters || b->pins || b->lost) return -FS_EBUSY;
        if (b->dirty) {
            if (!stage_ready(device(c,b->dev),b)) return -FS_EBUSY;
            int e=write_block(c,b); if (e) return e;
            return -FS_EAGAIN; /* recheck every slot after the unlocked write */
        }
    }
    half_deactivate(c,pg,h); half_activate(c,pg,h,1,true); return 0;
}
static void convert_page(struct block_cache *c, struct cache_page *pg, unsigned halves, unsigned *done, int *blocked) {
    if (!pg->data) return;
    fs_service(); /* <=two complete half preflights before the next page */
    for (unsigned h=0;h<2 && *done<halves;h++) if (!pg->layout[h]) {
        fs_service();
        int e=convert_half(c,pg,h);
        if (e==-FS_EAGAIN) { h--; continue; }
        if (e) *blocked=e; else ++*done;
    }
}
/* Later pages first, the inline header page last: a minimum cache still has
 * exactly one page to convert. Returns success when at least one half moved. */
static int convert(struct block_cache *c, unsigned halves) {
    unsigned done=0; int blocked=-FS_ENOMEM;
    for (struct cache_meta *m=c->meta; m && done<halves; m=m->next)
        for (unsigned i=m->count; i-- && done<halves;) convert_page(c,&m->pages[i],halves,&done,&blocked);
    if (done<halves && c->inline_page.data) convert_page(c,&c->inline_page,halves,&done,&blocked);
    return done ? 0 : blocked;
}
/* A 2048-byte device converts one eighth of the data pages (at least one),
 * as two halves each. Called with the cache lock held. */
static int layout_for(struct block_cache *c, struct blkdev *d) {
    if (d->sector_size!=2048 || c->slots[1]) return 0;
    unsigned pages=c->data_pages/8; if (!pages) pages=1;
    return convert(c,pages*2);
}
static struct cache_block *find(struct block_cache *c, struct blkdev *d, uint64_t lba) {
    unsigned work=0; c->lookups++;
    for (struct cache_block *b=*slot(c,bucket(c,d,lba)); b; b=b->hash_next) {
        scan_service(&work); c->lookup_probes++;
        if (b->dev==d && b->lba==lba && b->generation==d->media_generation && b->sector_size==d->sector_size) return b;
    }
    return 0;
}
/* Rebuild the index for `slots` cache slots: the old chains are walked once
 * and every hashed block moves to its new bucket. Only grows; called with the
 * cache lock held or before the cache is published. */
static void hash_resize(struct block_cache *c, uint32_t slots) {
    uint32_t buckets=CACHE_HASH_INLINE;
    while (buckets<slots/2 && buckets<CACHE_HASH_DIR*HASH_PER_PAGE) buckets*=2;
    if (buckets<=c->hash_mask+1) return;
    uint32_t pages=(buckets+HASH_PER_PAGE-1)/HASH_PER_PAGE;
    struct cache_block **fresh[CACHE_HASH_DIR]={0};
    for (uint32_t i=0;i<pages;i++) {
        fs_service();
        if (!(fresh[i]=fs_normal_page_alloc())) {
            while (i--) { cache_unclaim(fresh[i],MM_CACHE_META); fs_page_free(fresh[i]); }
            return;
        }
        cache_claim(fresh[i],MM_CACHE_META);
    }
    struct cache_block *moved=0;
    unsigned work=0;
    for (uint32_t h=0;h<=c->hash_mask;h++) {
        struct cache_block **head=slot(c,h);
        while (*head) {
            struct cache_block *b=*head; *head=b->hash_next;
            b->hash_next=moved; moved=b; scan_service(&work);
        }
    }
    for (uint32_t i=0;i<c->hash_pages;i++) { cache_unclaim(c->hash_dir[i],MM_CACHE_META); fs_page_free(c->hash_dir[i]); }
    memcpy(c->hash_dir,fresh,sizeof(fresh));
    c->hash_pages=pages; c->hash_mask=buckets-1;
    while (moved) {
        struct cache_block *b=moved; moved=b->hash_next;
        struct cache_block **head=slot(c,bucket(c,b->dev,b->lba));
        b->hash_next=*head; *head=b; scan_service(&work);
    }
}
/* Reserve a miss before dropping the lock. Failed fills retain their result
 * until existing waiters have consumed it, then the slot is reusable. */
static int get(struct block_cache *c, struct blkdev *d, uint64_t lba, bool read, struct cache_block **out, bool *issued) {
    if (issued) *issued=false;
    uint32_t wait_start=fs_now_ms();
retry:
    fs_service();
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    int e=fs_request_check(); if (e) return e;
    e=blkdev_range(d,lba,1); if (e) return e;
    if (!d->read) return -FS_EINVAL;
    if (!device(c,d)) return -FS_ENOSPC;
    if ((e=layout_for(c,d))) return e;
    struct cache_block *b=find(c,d,lba);
    { struct cost_probe *cost=fs_cost(); if (cost) cost->lookups++; } /* fx-q3io */
    if (b) {
        if (b->busy && !(read && readable_busy(b))) { if (issued && read) *issued=true; e=wait_block(c,b); if (e) return e; goto retry; }
        c->hits++; if (read) { c->demand_hits++; read_hit(); }
        prefetch_finish(c,b,read); touch_demand(c,b,read && background_io(),false); *out=b; return 0;
    }
    int blocked=-FS_ENOMEM; bool pending=false; struct cache_block *dirty=0;
    unsigned work=0, visits=0;
    /* Any clean slot first; only then the oldest healthy dirty one (fx-w32write:
     * the dirty slots are on their own lists). */
    for (unsigned dirt=0; dirt<2 && !b && !dirty; dirt++)
    for (unsigned list=d->sector_size==2048 ? 1u : 0u; list<2 && !b && !dirty; list++) {
        for (struct cache_block *x=(dirt ? c->dirty_lru : c->lru)[list].oldest; x; x=x->next) {
            /* The sleeping cache reservation stays held across service, so
             * LRU/hash nodes and this candidate retain their identity. */
            scan_service(&work); visits++;
            if (x->capacity<d->sector_size) continue;
            if (x->busy || x->waiters || x->pins || page_pinned(x->data)) { pending=true; continue; }
            struct cache_device *owner=x->dirty ? device(c,x->dev) : 0;
            if (!x->dirty) {
                if (x->lost) continue;   /* fx-dosclose round 3: resident */
                b=x; break;
            }
            if (owner && !owner->error && !x->phased && stage_ready(owner,x)) { dirty=x; break; }
            else if (owner && !owner->error && owner->ordered_pending) {
                if (read) {
                    /* A reader never issues dependent metadata. The live
                     * worker owns the early pressure checkpoint. */
                    request_writeback(c,owner); pending|=c->writer_online;
                } else {
                    int e=fault_absorb(owner,barrier(c,x->dev,0,0,false)); if (e) return e; goto retry;
                }
            }
            else if (owner && owner->error) blocked=owner->error;
        }
    }
    struct cost_probe *cost=fs_cost(); /* fx-q3io */
    if (cost) { cost->victims+=visits; cost->misses++; }
    if (!b) {
        if (dirty) {
            uint32_t elapsed=fs_now_ms()-wait_start;
            if (c->writer_online && elapsed<CACHE_CLEAN_WAIT_MS) {
                request_writeback(c,device(c,dirty->dev));
                wait_changed(c,CACHE_CLEAN_WAIT_MS-elapsed); goto retry;
            }
            c->cache_sync_evictions++; if (cost) cost->evict_sync++;
            (void)write_block(c,dirty); goto retry;
        }
        if (pending) { int e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE); if (e) return e; goto retry; }
        return blocked;
    }
    unhash(c,b); c->misses++; if (read) c->demand_misses++;
    b->dev=d; b->lba=lba; b->generation=d->media_generation; b->sector_size=(uint16_t)d->sector_size;
    b->invalid=false; b->io_error=0;
    struct cache_block **head=slot(c,bucket(c,d,lba)); b->hash_next=*head; *head=b;
    touch_demand(c,b,read && background_io(),true);
    if (!read && issued) *issued=true; /* fresh slot, contents undefined (f1-89 fill) */
    if (read) {
        if (issued) *issued=true;
        b->busy=true;
        e=read_transport(c,d,lba,1,b->data,0,0);
        if (c->refresh) c->refresh(c->refresh_ctx,d);
        if (!e && (b->invalid || b->generation!=d->media_generation || d->quarantined)) e=-FS_EIO;
        if (!e) e=blkdev_range(d,lba,1);
        b->busy=false; b->io_error=e;
        if (e) unhash(c,b);
        fs_event_wake(&c->changed);
        if (e) return e;
    }
    *out=b; return 0;
}
static unsigned meta_needed(unsigned data) { return data>1 ? (data-1+PAGES_PER_META-1)/PAGES_PER_META : 0; }
int cache_init(struct block_cache *c, size_t bytes) {
    memset(c,0,sizeof(*c)); fs_lock_init(&c->lock); fs_lock_init(&c->workspace_lock); fs_event_init(&c->changed); fs_event_init(&c->writer_kick); fs_lock_classify(&c->lock,3,0); fs_lock_classify(&c->workspace_lock,3,0);
    c->hash_mask=CACHE_HASH_INLINE-1;
    if (!bytes) bytes=CACHE_DEFAULT_BYTES;
    if (bytes<8192 || bytes>32u*1024u*1024u) { cache_destroy(c); return -FS_EINVAL; }
    size_t pages=bytes/4096;
    c->dirty_budget=(uint32_t)(bytes/8);
    if (c->dirty_budget>1024u*1024) c->dirty_budget=1024u*1024;
    c->report_time=fs_now_ms();
    /* Large caches batch up to 32 KiB of transport. Preserve the eight-slot
     * minimum and existing scan workspace for small caches. */
    if (pages>=64) {
        c->writeback_pages=8;
        c->writeback_buffer=fs_contig_alloc(c->writeback_pages*4096u);
        if (!c->writeback_buffer) goto fail;
        for (unsigned i=0;i<c->writeback_pages;i++) cache_claim(c->writeback_buffer+i*4096u,MM_CACHE_WORK);
    }
    c->workspace_pages=(uint32_t)(pages/16); if (!c->workspace_pages) c->workspace_pages=1;
    if (c->workspace_pages>256) c->workspace_pages=256;
    for (unsigned i=0;i<c->workspace_pages;i++) { fs_service(); if (!(c->workspace[i]=fs_page_alloc())) goto fail; cache_claim(c->workspace[i],MM_CACHE_WORK); }
    /* Budget: workspace + writeback + data + descriptors == bytes/4096. */
    unsigned room=(unsigned)(pages-c->workspace_pages-c->writeback_pages), data=room;
    while (data && data+meta_needed(data)>room) data--;
    if (!data) goto fail;
    struct cache_meta *m=0;
    for (unsigned i=0;i<data;i++) {
        /* 16 allocation/zero pages * 18 us <=288 us. */
        if (!(i & 15u)) fs_service();
        struct cache_page *pg;
        if (!i) pg=&c->inline_page;
        else {
            if (!m || m->count==PAGES_PER_META) {
                struct cache_meta *n=fs_page_alloc(); if (!n) goto fail;
                cache_claim(n,MM_CACHE_META);
                n->next=c->meta; if (c->meta) c->meta->prev=n; n->prev=0; c->meta=n; c->meta_pages++; m=n;
            }
            pg=&m->pages[m->count];
        }
        pg->data=fs_page_alloc(); if (!pg->data) goto fail; cache_claim(pg->data,MM_CACHE_DATA);
        if (i) m->count++;
        c->data_pages++;
        half_activate(c,pg,0,0,false); half_activate(c,pg,1,0,false);
    }
    hash_resize(c,c->blocks);
    return 0;
fail: cache_destroy(c); return -FS_ENOMEM;
}
/* C4 controller. No transport is called here: dirty debt is only scheduled.
 * Descriptor addresses stay stable; holes are reused, never compacted. */
uint32_t cache_initial_bytes(uint32_t usable, uint32_t free_pages, uint32_t high) {
    uint32_t ceiling=usable/8, initial=CACHE_DEFAULT_BYTES/4096;
    if (ceiling>CACHE_CEILING_BYTES/4096) ceiling=CACHE_CEILING_BYTES/4096;
    if (initial>ceiling) initial=ceiling;
    uint32_t available=free_pages>high ? free_pages-high : 0;
    if (initial>available) initial=available;
    return initial<CACHE_FLOOR_BYTES/4096 ? 0 : initial*4096;
}
int cache_adaptive_enable(struct block_cache *c, uint32_t usable) {
    fs_lock_take(&c->lock);
    uint32_t ceiling=usable/8;
    if (ceiling>CACHE_CEILING_BYTES/4096) ceiling=CACHE_CEILING_BYTES/4096;
    int e=ceiling<CACHE_FLOOR_BYTES/4096 || total_pages(c)>ceiling ||
        total_pages(c)<CACHE_FLOOR_BYTES/4096 ? -FS_ENOMEM : 0;
    if (!e) {
        c->floor_pages=CACHE_FLOOR_BYTES/4096; c->ceiling_pages=ceiling;
        /* Growth never outruns the index: size it once for the ceiling. */
        hash_resize(c,ceiling*CACHE_PAGE_SLOTS);
        c->adaptive=true; c->window_time=fs_now_ms();
        if (reclaim_cache_register) reclaim_cache_register(c);
        c->window_hits=c->demand_hits; c->window_misses=c->demand_misses;
    }
    fs_lock_drop(&c->lock); return e;
}
static void stream_decay(struct cache_stream *s) {
    __atomic_add_fetch(&s->generation,1,__ATOMIC_RELEASE); s->pending=0; s->sequential=0; s->window_bytes=0;
    s->planned_end=0;
    s->last_useful=s->useful;
}
static uint64_t slice_clock(void) {
#ifdef FS_HOST
    struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
    return (uint64_t)t.tv_sec*1000000+(uint32_t)t.tv_nsec/1000;
#else
    return ktime_cycles();
#endif
}
static uint32_t slice_us(uint64_t start) {
#ifdef FS_HOST
    return (uint32_t)(slice_clock()-start);
#else
    uint64_t delta=ktime_cycles()-start;
    return g_tsc_per_ms ? (uint32_t)(delta/g_tsc_per_ms*1000+(delta%g_tsc_per_ms)*1000/g_tsc_per_ms) : 0;
#endif
}
/* A transitioning scattered pin may still require a vector lookup. Reclaim
 * waits for its descriptor publication, then excludes a new transition
 * through the final single-frame release. No large pin walk in this hook. */
static bool trim_free_begin(uint32_t *flags) {
#ifndef FS_HOST
    *flags=irq_save();
#else
    *flags=0;
#endif
    if (ledger_pin_transition && ledger_pin_transition()) {
#ifndef FS_HOST
        irq_restore(*flags);
#endif
        return false;
    }
    return true;
}
static void trim_free_end(uint32_t flags) {
#ifndef FS_HOST
    irq_restore(flags);
#else
    (void)flags;
#endif
}
static bool reclaim_page(struct block_cache *c, struct cache_page *pg) {
    bool pinned=page_pinned(pg->data), dirty=false, error=false;
    uint32_t speculative=0;
    for (unsigned i=0;i<CACHE_PAGE_SLOTS;i++) {
        if (pg->layout[i/SLOTS_512] && i%SLOTS_512) continue;
        struct cache_block *b=&pg->b[i];
        pinned|=b->busy || b->waiters || b->pins || b->lost;
        if (b->speculative) speculative+=b->sector_size;
        if (b->dirty) {
            dirty=true; struct cache_device *s=device(c,b->dev);
            if (s && s->error) error=true;
            else if (s) request_writeback(c,s);
        } else if (!b->speculative && b->io_error) error=true;
    }
    c->blocked_pinned+=pinned; c->blocked_dirty+=dirty; c->blocked_error+=error;
    if (pinned || dirty || error || c->speculative_bytes-speculative>(total_pages(c)-1)*4096u/8) return false;
    half_deactivate(c,pg,0); half_deactivate(c,pg,1);
    cache_unclaim(pg->data,MM_CACHE_DATA); fs_page_free(pg->data); pg->data=0;
    c->data_pages--; return true;
}
static void cache_reclaim_slice(struct block_cache *c) {
    uint64_t start=slice_clock();
    c->slice_pages=c->slice_scanned=0;
    c->blocked_pinned=c->blocked_dirty=c->blocked_error=0;
    /* At most 64 page preflights (eight descriptors each). Stop at 500 us,
     * leaving 500 us for the final preflight/unhash/free and accounting.
     * The rotating cursor makes a dirty/pinned prefix unable to starve clean
     * pages later in the cache. The inline page and fixed workspace remain. */
    while (total_pages(c)>c->floor_pages && c->slice_pages<CACHE_STEP_PAGES &&
           c->slice_scanned<CACHE_STEP_PAGES && slice_us(start)<500) {
        if (!c->meta) break;
        if (!c->reclaim_meta) { c->reclaim_meta=c->meta; c->reclaim_index=0; }
        struct cache_meta *m=c->reclaim_meta;
        if (c->reclaim_index>=m->count) {
            c->reclaim_meta=m->next ? m->next : c->meta; c->reclaim_index=0; continue;
        }
        struct cache_page *pg=&m->pages[c->reclaim_index++]; c->slice_scanned++;
        if (pg->data && reclaim_page(c,pg)) c->slice_pages++;
        bool empty=true;
        for (unsigned i=0;i<m->count;i++) if (m->pages[i].data) { empty=false; break; }
        if (empty && !page_pinned(m) && c->slice_pages<CACHE_STEP_PAGES && total_pages(c)>c->floor_pages &&
            c->speculative_bytes<=(total_pages(c)-1)*4096u/8) {
            struct cache_meta **at=&c->meta;
            while (*at!=m) at=&(*at)->next;
            *at=m->next; if (m->next) m->next->prev=m->prev; c->reclaim_meta=m->next; c->reclaim_index=0;
            cache_unclaim(m,MM_CACHE_META); fs_page_free(m); c->meta_pages--; c->slice_pages++;
        }
    }
    c->scanned_pages+=c->slice_scanned; c->reclaimed_pages+=c->slice_pages;
    if (c->slice_pages) c->reclaims++;
    uint32_t us=slice_us(start); if (us>c->max_slice_us) c->max_slice_us=us;
}
/* f0-48 calls the C4 hook one physical-frame preflight at a time. Empty
 * descriptor slots and cursor advances consume the same scan allowance.
 * Empty metadata pages use constant-time unlinking, as separate preflights. */
void cache_reclaim_step(struct block_cache *c, bool speculative, struct reclaim_result *out)
{
    *out=(struct reclaim_result){0};
    fs_lock_take(&c->lock);
    if (!c->adaptive || total_pages(c)<=c->floor_pages || !c->meta) {
        c->trim_page=0; c->trim_prev=0;
        out->done=true; fs_lock_drop(&c->lock); return;
    }
    out->scanned=1;
    if (ledger_pin_transition && ledger_pin_transition()) { out->pinned=1; goto done; }
    if (!c->trim_page) {
        if (!c->reclaim_meta) { c->reclaim_meta=c->meta; c->reclaim_index=0; }
        struct cache_meta *m=c->reclaim_meta;
        if (c->reclaim_index>=m->count) {
            c->reclaim_meta=m->next; c->reclaim_index=0;
            bool empty=true;
            for (unsigned i=0;i<m->count;i++) if (m->pages[i].data) { empty=false; break; }
            if (empty && !page_pinned(m) && c->speculative_bytes<=(total_pages(c)-1)*4096u/8) {
                uint32_t flags;
                if (!trim_free_begin(&flags)) { out->pinned=1; goto done; }
                if (m->prev) m->prev->next=m->next; else c->meta=m->next;
                if (m->next) m->next->prev=m->prev;
                cache_unclaim(m,MM_CACHE_META); fs_page_free(m); c->meta_pages--;
                out->reclaimed=1; c->reclaimed_pages++; c->reclaims++;
                trim_free_end(flags);
            }
            out->done=!c->reclaim_meta; goto done;
        }
        c->trim_page=&m->pages[c->reclaim_index++]; c->trim_slot=0; c->trim_prev=0;
    }
    struct cache_page *pg=c->trim_page;
    if (!pg->data) goto skip;
    bool unused=true, error=false; uint32_t spec=0;
    out->pinned=page_pinned(pg->data);
    for (unsigned i=0;i<CACHE_PAGE_SLOTS;i++) {
        if (pg->layout[i/SLOTS_512] && i%SLOTS_512) continue;
        struct cache_block *b=&pg->b[i];
        out->pinned|=b->waiters!=0 || b->pins!=0 || b->lost; out->inflight|=b->busy;
        if (b->dev && !b->speculative) unused=false;
        if (b->speculative) spec+=b->sector_size;
        if (b->dirty) {
            out->dirty=1; struct cache_device *d=device(c,b->dev);
            if (d && !d->error) request_writeback(c,d);
        } else if (!b->speculative && b->io_error) error=true;
    }
    if (out->pinned || out->inflight || out->dirty || error || (speculative && !unused) ||
        c->speculative_bytes-spec>(total_pages(c)-1)*4096u/8) goto skip;
    /* Do not run C4's unbounded hash search in a scanner preflight. Detach
     * at most 32 links per continuation. Descriptors stay resident; a saved
     * predecessor is usable only while it still belongs to this bucket.
     * Readers/writers may reuse detached slots between calls: recheck the
     * whole frame on every continuation and before final release. */
    unsigned probes=0;
    while (c->trim_slot<CACHE_PAGE_SLOTS) {
        unsigned i=c->trim_slot;
        if ((pg->layout[i/SLOTS_512] && i%SLOTS_512) || !pg->b[i].dev) {
            c->trim_slot++; c->trim_prev=0; continue;
        }
        struct cache_block *b=&pg->b[i], *prev=c->trim_prev;
        uint32_t h=bucket(c,b->dev,b->lba);
        if (prev==b || (prev && (!prev->dev || bucket(c,prev->dev,prev->lba)!=h))) prev=0;
        struct cache_block **at=prev?&prev->hash_next:slot(c,h);
        while (*at && *at!=b && probes<32) {
            prev=*at; at=&prev->hash_next; probes++;
        }
        if (probes==32) { c->trim_prev=prev; goto done; }
        if (!*at) goto skip; /* concurrent identity change: retry a later pass */
        *at=b->hash_next; b->hash_next=0; prefetch_finish(c,b,false); b->dev=0;
        c->trim_slot++; c->trim_prev=0; probes++;
        if (probes==32) goto done;
    }
    for (unsigned i=0;i<CACHE_PAGE_SLOTS;i++) if (pg->b[i].dev) {
        c->trim_slot=0; c->trim_prev=0; goto done;
    }
    uint32_t flags;
    if (!trim_free_begin(&flags)) { out->pinned=1; goto skip; }
    half_deactivate(c,pg,0); half_deactivate(c,pg,1);
    cache_unclaim(pg->data,MM_CACHE_DATA); fs_page_free(pg->data); pg->data=0;
    c->data_pages--; out->reclaimed=1; c->reclaimed_pages++; c->reclaims++;
    trim_free_end(flags);
skip:
    c->trim_page=0; c->trim_prev=0;
done:
    c->scanned_pages+=out->scanned;
    fs_lock_drop(&c->lock);
}
static void grow_window(struct block_cache *c, uint32_t allowance) {
    unsigned before=total_pages(c), limit=before+allowance;
    if (limit>c->ceiling_pages) limit=c->ceiling_pages;
    while (total_pages(c)<limit) {
#ifdef FS_HOST
        if (ledger_snapshot && ledger_pressure)
#endif
        {
            struct mm_ledger memory; ledger_snapshot(&memory);
            if (ledger_pressure() || memory.zone[2].free<=memory.high+2) break;
        }
        struct cache_page *pg=0; struct cache_meta *m=0;
        for (m=c->meta;m && !pg;m=m->next) {
            for (unsigned i=0;i<m->count;i++) if (!m->pages[i].data) { pg=&m->pages[i]; break; }
            if (!pg && m->count<PAGES_PER_META) pg=&m->pages[m->count++];
        }
        if (!pg) {
            if (total_pages(c)+2>limit) break;
            m=fs_normal_page_alloc(); if (!m) break;
            cache_claim(m,MM_CACHE_META); m->next=c->meta; if (c->meta) c->meta->prev=m; m->prev=0; c->meta=m; c->meta_pages++;
            pg=&m->pages[m->count++];
        }
        pg->data=fs_normal_page_alloc(); if (!pg->data) break;
        cache_claim(pg->data,MM_CACHE_DATA); c->data_pages++;
        half_activate(c,pg,0,0,true); half_activate(c,pg,1,0,true);
        if (!(c->data_pages&15u)) fs_service();
    }
    if (total_pages(c)>before) c->growths++;
}
void cache_adaptive_tick(struct block_cache *c, uint32_t now, uint32_t free_pages, uint32_t high, bool pressure) {
    if (!c->adaptive) return;
    fs_lock_take(&c->lock);
    if (pressure && !c->pressure) {
        for (struct cache_stream *s=c->streams;s;s=s->next) stream_decay(s);
    }
    c->pressure=pressure;
    if (pressure) { c->useful_windows=0; if (!reclaim_cache_register) cache_reclaim_slice(c); }
    uint32_t elapsed=now-c->window_time;
    if (elapsed>=CACHE_WINDOW_MS) {
        uint64_t hits=c->demand_hits-c->window_hits, misses=c->demand_misses-c->window_misses;
        bool poor=c->prefetch_wasted>=CACHE_PREFETCH_MIN && c->prefetch_wasted>c->prefetch_useful;
        bool useful=!pressure && free_pages>high+CACHE_STEP_PAGES && !poor &&
            c->dirty_bytes<=c->dirty_budget && hits && misses;
        if (elapsed>=2*CACHE_WINDOW_MS) c->useful_windows=0;
        c->useful_windows=useful ? c->useful_windows+1 : 0;
        if (c->useful_windows>=2) {
            grow_window(c,CACHE_STEP_PAGES); c->useful_windows=2;
        }
        c->window_time=now; c->window_hits=c->demand_hits; c->window_misses=c->demand_misses;
    }
    /* Preserve C1's formula as C changes, including its 1 MiB ceiling. */
    c->dirty_budget=total_pages(c)*4096u/8;
    if (c->dirty_budget>1024u*1024u) c->dirty_budget=1024u*1024u;
    fs_lock_drop(&c->lock);
}
static void stream_begin_locked(struct block_cache *c, struct cache_stream *s, struct blkdev *d, uint64_t offset) {
    if (!s->cache) { s->cache=c; s->next=c->streams; c->streams=s; s->generation=1; }
    c->demand_active++;
    for (struct cache_stream *other=c->streams;other;other=other->next)
        if (other!=s && (other->pending || other->outstanding || other->resident || other->planned_end)) stream_decay(other);
    if (s->dev!=d || s->media_generation!=d->media_generation || offset!=s->last_offset || c->pressure) stream_decay(s);
    s->dev=d; s->media_generation=d->media_generation;
}
void cache_stream_begin(struct block_cache *c, struct cache_stream *s, struct blkdev *d, uint64_t offset) {
    fs_lock_take(&c->lock);
    stream_begin_locked(c,s,d,offset);
    fs_lock_drop(&c->lock);
}
static uint32_t stream_end_locked(struct cache_stream *s, uint64_t offset, size_t done, bool success) {
    struct block_cache *c=s->cache; if (!c) return 0;
    c->demand_active--;
    if (!success || !done || c->pressure || s->dev->media_generation!=s->media_generation) stream_decay(s);
    else {
        s->last_offset=offset+done;
        if (s->sequential<2) s->sequential++;
        if (s->sequential>=2) {
            if (!s->window_bytes) s->window_bytes=CACHE_PREFETCH_MIN;
            else if (s->useful>s->last_useful && s->window_bytes<CACHE_PREFETCH_MAX) s->window_bytes*=2;
        }
        s->last_useful=s->useful;
    }
    unsigned limit = cache_read_limit();
    if (s->window_bytes > limit) s->window_bytes = limit;
    /* A warm window has no speculative tags: queue() found it resident.
     * Replanning it on every 1/2/4-byte archive read repeatedly walks FAT
     * links and probes the same cache hashes. Refill after consuming half
     * the examined range, just as a cold window uses its resident count.
     * This never bypasses a demand lookup, even if those bytes were evicted. */
    bool refill=s->planned_end<=s->last_offset || s->planned_end-s->last_offset<=s->window_bytes/2;
    uint32_t window=refill && !s->pending && !s->outstanding && s->resident<s->window_bytes/2 ? s->window_bytes : 0;
    return window;
}
uint32_t cache_stream_end(struct cache_stream *s, uint64_t offset, size_t done, bool success) {
    struct block_cache *c=s->cache; if (!c) return 0;
    fs_lock_take(&c->lock);
    uint32_t window=stream_end_locked(s,offset,done,success);
    fs_lock_drop(&c->lock); return window;
}
/* fx-dosdisk: the read-ahead a stream queued and no writer pass has issued
 * yet (cache lock held). Windows 98's file systems "can use the
 * protected-mode cache (VCACHE) for read-ahead" (Resource Kit ch. 10, "File
 * System Management"); contract C4 keeps a 16-64 KiB window per sequential
 * stream. Here the storage writer issues it, so an owed window bounds the
 * writer's wait (cache_writer_wait_ms) instead of depending on one kick: a
 * kick wakes the writer at the reader's next blocking point, which is
 * normally the same stream's next demand read, and that pass finds
 * demand_active and issues nothing. Until fx-idle43 the writer polled every
 * 10 ms and retried; with the 250 ms housekeeping wait the window stayed
 * queued and each 4 KiB of a sequential DOS load became the reader's own
 * device command (docs/validation/fx-dosdisk.md). */
static void prefetch_owed_publish(struct block_cache *c) {
    bool owed=false;
    /* Dirty debt over the budget defers read-ahead to the write-back the
     * writer's own deadlines schedule; that pass publishes again. */
    if (c->writeback_buffer && !c->pressure && c->dirty_bytes<=c->dirty_budget)
        for (struct cache_stream *s=c->streams;s && !owed;s=s->next) owed=s->pending && !s->outstanding;
    __atomic_store_n(&c->prefetch_owed,owed,__ATOMIC_RELEASE);
}
void cache_stream_queue(struct cache_stream *s, uint64_t lba, uint32_t count) {
    struct block_cache *c=s->cache; if (!c || !count) return;
    fs_lock_take(&c->lock);
    if (!c->pressure && !s->pending && !s->outstanding && s->window_bytes &&
        s->media_generation==s->dev->media_generation && !blkdev_range(s->dev,lba,count)) {
        s->lba=lba; s->pending=count>s->window_bytes/512 ? s->window_bytes/512 : count;
        s->planned_end=((s->last_offset+511u)&~(uint64_t)511u)+(uint64_t)s->pending*512u;
        /* fx-23: skip the writer pass when the window is already resident
         * (a cached sequential file); otherwise only the writer is woken. */
        while (s->pending && find(c,s->dev,s->lba)) { s->lba++; s->pending--; }
        if (s->pending) { prefetch_owed_publish(c); kick_writer(c); }
    }
    fs_lock_drop(&c->lock);
}
void cache_stream_cancel(struct cache_stream *s) {
    struct block_cache *c=s->cache; if (!c) return;
    fs_lock_take(&c->lock); stream_decay(s); fs_lock_drop(&c->lock);
}
void cache_stream_close(struct cache_stream *s) {
    struct block_cache *c=s->cache; if (!c) return;
    fs_lock_take(&c->lock); stream_decay(s);
    while (s->outstanding) fs_event_wait(&c->changed,&c->lock);
    unsigned work=0;
    for (struct cache_block *b=first_block(c);b && s->resident;b=next_block(c,b)) {
        scan_service(&work);
        if (b->speculative && b->prefetch_owner==s) unhash(c,b);
    }
    struct cache_stream **at=&c->streams; while (*at && *at!=s) at=&(*at)->next;
    if (*at) *at=s->next;
    s->cache=0; s->next=0; fs_lock_drop(&c->lock);
}
struct prefetch_context { struct cache_stream *stream;
    struct blkdev *dev; uint32_t generation, media_generation; };
static bool prefetch_cancelled(void *arg) {
    struct prefetch_context *p=arg; struct cache_stream *s=p->stream;
    /* Worker context callbacks cannot acquire cache (the transport may be
     * called while reacquiring it). Acquire loads publish cancellation. */
    return __atomic_load_n(&s->generation,__ATOMIC_ACQUIRE)!=p->generation ||
        p->dev->media_generation!=p->media_generation || p->dev->quarantined;
}
static uint64_t prefetch_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; }
static void prefetch_pause(void *arg) {
    (void)arg;
#ifdef FS_HOST
    struct timespec t={0,100000}; nanosleep(&t,0);
#else
    task_sleep_ms(1);
#endif
}
bool cache_prefetch_tick(struct block_cache *c) {
    fs_lock_take(&c->lock);
    struct cache_stream *s=c->streams;
    while (s && (!s->pending || s->outstanding)) s=s->next;
    if (!s || c->pressure || c->demand_active || c->batch_busy || !c->writeback_buffer || c->dirty_bytes>c->dirty_budget) {
        /* fx-dosdisk: deferred behind a demand read or a batch, the window
         * stays owed and the writer retries; nothing queued, pressure
         * (which decayed every stream) or dirty debt ends the retry. */
        prefetch_owed_publish(c); fs_lock_drop(&c->lock); return false;
    }
    struct blkdev *d=s->dev;
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    if (d->logical || d->sector_size!=512 || s->media_generation!=d->media_generation || d->quarantined) {
        stream_decay(s); prefetch_owed_publish(c); fs_lock_drop(&c->lock); return false;
    }
    /* Skip shared hits, including dirty data, without touching or crediting
     * them. Only genuinely missing, cleanly reservable blocks are speculative. */
    while (s->pending && find(c,d,s->lba)) { s->lba++; s->pending--; }
    uint32_t count=s->pending, cap=total_pages(c)*4096u/8;
    uint32_t room=cap>c->speculative_bytes ? (cap-c->speculative_bytes)/512 : 0;
    if (count>room) count=room;
    if (count>c->writeback_pages*8) count=c->writeback_pages*8;
    for (unsigned i=0;i<count;i++) if (find(c,d,s->lba+i) || filling(c,d,s->lba+i)) { count=i; break; }
    struct cache_block *blocks[CACHE_WRITEBACK_BLOCKS]; unsigned n=0;
    for (struct cache_block *b=c->lru[0].oldest;b && n<count;b=b->next) {
        if (b->busy || b->waiters || b->pins || b->dirty || b->speculative || b->lost || page_pinned(b->data)) continue;
        unhash(c,b); b->dev=d; b->lba=s->lba+n; b->generation=d->media_generation;
        b->sector_size=512; b->invalid=false; b->io_error=0; b->busy=true;
        struct cache_block **head=slot(c,bucket(c,d,b->lba)); b->hash_next=*head; *head=b; blocks[n++]=b;
    }
    if (!n) { s->pending=0; prefetch_owed_publish(c); fs_lock_drop(&c->lock); return false; }
    uint64_t lba=s->lba; s->lba+=n; s->pending-=n; s->outstanding++; c->batch_busy=true;
    /* In-flight bytes also consume the speculation cap, not just completions. */
    c->speculative_bytes+=n*512; s->resident+=n*512;
    if (c->speculative_bytes>c->speculative_peak) c->speculative_peak=c->speculative_bytes;
    struct cache_device *state=device(c,d); uint32_t epoch=state ? state->epoch : 0;
    struct prefetch_context context={s,d,s->generation,s->media_generation};
    struct vfs_request request={.arg=&context,.deadline=UINT64_MAX,.now=prefetch_now,
        .cancelled=prefetch_cancelled,.pause=prefetch_pause};
    fs_lock_drop(&c->lock);
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    /* fx-ataerr round 2: a speculative read is read-ahead (failfast); the
     * blocks it completed before a bad sector are kept. */
    uint32_t done=0;
    int e=blkdev_request_ex(d,BLK_READ,lba,n,c->writeback_buffer,BLK_SPECULATIVE,0,0,&done);
    fs_request_leave(&scope);
    fs_lock_take(&c->lock);
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    state=device(c,d);
    if (!state || state->epoch!=epoch || prefetch_cancelled(&context)) { e=-VFS_ECANCELLED; done=0; }
    c->prefetch_commands++;
    c->speculative_bytes-=n*512; s->resident-=n*512;
    for (unsigned i=0;i<n;i++) {
        struct cache_block *b=blocks[i]; b->busy=false; b->io_error=0;
        if ((e && i>=done) || b->invalid) { unhash(c,b); s->wasted+=512; c->prefetch_wasted+=512; }
        else {
            memcpy(b->data,c->writeback_buffer+i*512,512); b->speculative=true;
            b->prefetch_owner=s; b->prefetch_generation=context.generation;
            c->speculative_bytes+=512; s->resident+=512;
        }
    }
    if (e) stream_decay(s);
    s->outstanding--; c->batch_busy=false; fs_event_wake(&c->changed);
    prefetch_owed_publish(c); /* the rest of this window, or another stream's */
    fs_lock_drop(&c->lock); return true;
}

void cache_destroy(struct block_cache *c) {
    if (reclaim_cache_unregister) reclaim_cache_unregister(c);
    while (c->streams) cache_stream_close(c->streams);
    if (c->writeback_buffer) for (unsigned i=0;i<c->writeback_pages;i++) cache_unclaim(c->writeback_buffer+i*4096u,MM_CACHE_WORK);
    fs_contig_free(c->writeback_buffer,c->writeback_pages*4096u);
    if (c->inline_page.data) { cache_unclaim(c->inline_page.data,MM_CACHE_DATA); fs_page_free(c->inline_page.data); }
    while (c->meta) {
        struct cache_meta *m=c->meta; c->meta=m->next;
        for (unsigned i=0;i<m->count;i++) { fs_service(); cache_unclaim(m->pages[i].data,MM_CACHE_DATA); fs_page_free(m->pages[i].data); }
        cache_unclaim(m,MM_CACHE_META); fs_page_free(m);
    }
    for (unsigned i=0;i<c->workspace_pages;i++) { fs_service(); cache_unclaim(c->workspace[i],MM_CACHE_WORK); fs_page_free(c->workspace[i]); }
    for (unsigned i=0;i<c->hash_pages;i++) { cache_unclaim(c->hash_dir[i],MM_CACHE_META); fs_page_free(c->hash_dir[i]); }
    fs_lock_destroy(&c->lock); fs_lock_destroy(&c->workspace_lock); fs_event_destroy(&c->changed); fs_event_destroy(&c->writer_kick);
    memset(c,0,sizeof(*c));
}
int cache_attach(struct block_cache *c, struct blkdev *d) {
    if (!c || !d || (d->sector_size!=512 && d->sector_size!=2048)) return -FS_EINVAL;
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    int e=device(c,d) ? layout_for(c,d) : -FS_ENOSPC;
    fs_lock_drop(&c->lock); return e;
}
static void stats_page(struct block_cache *c, struct cache_page *pg, struct cache_stats *out) {
    if (!pg->data) return;
    bool pinned=page_pinned(pg->data), dirty=false, error=false;
    for (unsigned i=0;i<CACHE_PAGE_SLOTS;i++) {
        if (pg->layout[i/SLOTS_512] && i%SLOTS_512) continue;
        struct cache_block *b=&pg->b[i];
        pinned|=b->busy || b->waiters || b->pins; dirty|=b->dirty;
        if (b->dirty) { struct cache_device *owner=device(c,b->dev); error|=owner && owner->error; }
        else if (!b->speculative && b->io_error) error=true;
    }
    out->pinned_data+=pinned; out->dirty_data+=dirty; out->error_data+=error;
    out->unreclaimable_data+=pinned || dirty || error;
}
static void stats_locked(struct block_cache *c, struct cache_stats *out) {
    *out=(struct cache_stats){ .pages=c->workspace_pages+c->data_pages+c->meta_pages+c->writeback_pages,
        .data_pages=c->data_pages, .meta_pages=c->meta_pages, .workspace_pages=c->workspace_pages,
        .writeback_pages=c->writeback_pages,
        .slots_512=c->slots[0], .slots_2048=c->slots[1], .hits=c->hits, .misses=c->misses, .writes=c->writes,
        .dirty_bytes=c->dirty_bytes,.dirty_budget=c->dirty_budget,.throttle_bytes=2*c->dirty_budget,
        .tick_flushed=c->tick_flushed,.max_flush_ms=c->max_flush_ms,.max_writer_wait_ms=c->max_writer_wait_ms,
        .cache_sync_evictions=c->cache_sync_evictions,.writer_waits=c->writer_waits,.writer_wait_ms=c->writer_wait_ms };
    out->floor_pages=c->floor_pages; out->ceiling_pages=c->ceiling_pages;
    out->growths=c->growths; out->reclaims=c->reclaims; out->reclaimed_pages=c->reclaimed_pages;
    out->speculative_bytes=c->speculative_bytes; out->speculative_peak=c->speculative_peak;
    out->slice_pages=c->slice_pages; out->slice_scanned=c->slice_scanned; out->max_slice_us=c->max_slice_us;
    out->blocked_pinned=c->blocked_pinned; out->blocked_dirty=c->blocked_dirty; out->blocked_error=c->blocked_error;
    out->prefetch_useful=c->prefetch_useful; out->prefetch_wasted=c->prefetch_wasted;
    out->prefetch_commands=c->prefetch_commands;
    out->hash_buckets=c->hash_mask+1; out->hash_pages=c->hash_pages;
    out->lookups=c->lookups; out->lookup_probes=c->lookup_probes;
    stats_page(c,&c->inline_page,out);
    unsigned work=0;
    for (struct cache_meta *m=c->meta;m;m=m->next) for (unsigned i=0;i<m->count;i++) {
        scan_service(&work); stats_page(c,&m->pages[i],out);
    }
}
void cache_stats(struct block_cache *c, struct cache_stats *out) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); stats_locked(c,out);
    fs_lock_drop(&c->lock);
}
int cache_read(struct block_cache *c, struct blkdev *d, uint64_t lba, void *buf) {
    if (!buf) return -FS_EINVAL;
    int admission=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (admission) return admission;
    struct cache_block *b;
    struct cache_fill *fill=d ? filling(c,d,lba) : 0;
    if (fill && !find(c,d,lba)) {
        bool again; int e=join_demand(c,fill,lba,1,buf,0,&again);
        if (!again) { fs_lock_drop(&c->lock); return e; }
    }
    bool issued=false;
    uint32_t generation=d ? d->media_generation : 0;
    int e=get(c,d,lba,true,&b,&issued);
    if (!e) memcpy(buf,b->data,d->sector_size);
    else if (!issued && !fs_request_check() && !blkdev_range(d,lba,1) && d->read) {
        /* All slots may contain dirty data pinned by failed writeback.
         * A miss still has a read transport; never retry an issued read. */
        struct cache_device *state=device(c,d);
        uint32_t epoch=state ? state->epoch : 0;
        e=read_transport(c,d,lba,1,buf,0,0);
        if (c->refresh) c->refresh(c->refresh_ctx,d);
        state=device(c,d);
        if (!e && (!state || epoch!=state->epoch || generation!=d->media_generation || d->quarantined)) e=-FS_EIO;
    }
    fs_lock_drop(&c->lock); return e;
}
/* fx-hlis5: also 2048-byte optical sectors (ISO 9660 file data): one READ(10)
 * of up to BLKDEV_READ_BYTES instead of one packet command per sector. A
 * 2048-byte sector only lands in a 2048-byte slot (layout_for, get()). */
/* *device_error (may be NULL): the run failed in its transport with a
 * device error on an unchanged medium and cache epoch (fx-ataerr round 2). */
static int read_run(struct block_cache *c, struct blkdev *d, uint64_t lba, uint32_t count, void *buf, unsigned flags,
                    bool *device_error) {
    if (device_error) *device_error=false;
    if (!c || !d || !buf || (d->sector_size!=512 && d->sector_size!=2048) || !count ||
        count>BLKDEV_READ_BYTES/d->sector_size) return -FS_EINVAL;
    const uint32_t ss=d->sector_size;
    int admission=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (admission) return admission;
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    int e=fs_request_check(); if (!e) e=blkdev_range(d,lba,count);
    if (!e && !d->read) e=-FS_EINVAL;
    if (!e && !device(c,d)) e=-FS_ENOSPC;
    if (!e) e=layout_for(c,d);
    struct cache_device *state=!e ? device(c,d) : 0;
    uint32_t epoch=state ? state->epoch : 0;
    uint32_t hits[BLKDEV_READ_SECTORS/32]={0}, generation=d->media_generation;
    bool background=background_io();
    for (unsigned i=0; !e && i<count; i++) {
        if (!(i & 15u)) fs_service(); /* 16 short hash walks plus <=8 KiB copy */
        struct cache_block *b=find(c,d,lba+i);
        if (b && b->busy && !readable_busy(b)) { e=wait_block(c,b); if (e) break; b=find(c,d,lba+i); }
        if (b) {
            prefetch_finish(c,b,true); c->demand_hits++; read_hit();
            memcpy((uint8_t *)buf+i*ss,b->data,ss);
            hits[i/32]|=1u<<(i%32); c->hits++; touch_demand(c,b,background,false);
        } else {
            struct cache_fill *fill=filling(c,d,lba+i);
            if (fill) {
                bool again; e=join_demand(c,fill,lba+i,1,(uint8_t *)buf+i*ss,flags,&again);
                if (again) e=0;                  /* read below as a miss */
                else if (!e) hits[i/32]|=1u<<(i%32);
            }
        }
    }
    for (unsigned i=0; !e && i<count;) {
        if (!(i & 15u)) fs_service();
        if (hits[i/32] & (1u<<(i%32))) { i++; continue; }
        /* Recheck after any preceding unlocked transport. */
        struct cache_block *existing=find(c,d,lba+i);
        if (existing) {
            if (existing->busy && !readable_busy(existing)) { e=wait_block(c,existing); continue; }
            prefetch_finish(c,existing,true); c->demand_hits++; read_hit();
            memcpy((uint8_t *)buf+i*ss,existing->data,ss); i++; continue;
        }
        struct cache_fill *fill=filling(c,d,lba+i);
        if (fill) {
            bool again; e=join_demand(c,fill,lba+i,1,(uint8_t *)buf+i*ss,flags,&again);
            if (again) e=0;                      /* the failed read-ahead is no longer joinable */
            else i++;
            continue;
        }
        unsigned end=i+1;
        while (end<count && !(hits[end/32] & (1u<<(end%32))) && !find(c,d,lba+end) && !filling(c,d,lba+end)) end++;
        struct cache_block *reserved[BLKDEV_READ_SECTORS]={0};
        /* Reserve only available clean slots. A run larger than the cache
         * still uses one command; uncached bytes remain in the caller buffer. */
        for (unsigned j=i; j<end; j++) {
            if (!(j & 15u)) fs_service();
            struct cache_block *b=0;
            unsigned work=0;
            for (unsigned list=ss==2048 ? 1u : 0u; list<2 && !b; list++)
                for (struct cache_block *x=c->lru[list].oldest; x; x=x->next) {
                    scan_service(&work);
                    if (x->capacity<ss) continue;
                    if (!x->busy && !x->waiters && !x->pins && !x->dirty && !x->lost && !page_pinned(x->data)) { b=x; break; }
                }
            if (!b) continue;
            unhash(c,b); b->dev=d; b->lba=lba+j; b->generation=generation; b->sector_size=(uint16_t)ss;
            b->busy=true; b->invalid=false; b->io_error=0;
            struct cache_block **head=slot(c,bucket(c,d,b->lba)); b->hash_next=*head; *head=b;
            touch_demand(c,b,background,true); reserved[j]=b; c->misses++;
        }
        c->demand_misses+=end-i;
        if (file_read_cancelled && file_read_cancelled()) e=-4;
        if (!e) e=blkdev_range(d,lba+i,end-i);
        /* fx-ataerr round 2: the sectors a failed read completed before its
         * bad sector stay cached (Linux: the buffers inside good_bytes are
         * up to date); the rest fail. */
        uint32_t done=0; bool transported=false;
        if (!e) {
            transported=true;
            e=read_transport(c,d,lba+i,end-i,(uint8_t *)buf+i*ss,flags,&done);
        }
        if (c->refresh) c->refresh(c->refresh_ctx,d);
        state=device(c,d);
        if (!state || epoch!=state->epoch || d->media_generation!=generation || d->quarantined) {
            if (!e) e=-FS_EIO;
            done=0;
        } else if (e==-FS_EIO && transported && device_error) *device_error=true;
        for (unsigned j=i; j<end; j++) if (reserved[j] && reserved[j]->invalid && !e) e=-FS_EIO;
        for (unsigned j=i; j<end; j++) if (reserved[j]) {
            struct cache_block *b=reserved[j]; b->busy=false;
            bool good=!e || j-i<done;
            /* A failed read-ahead block leaves no error to its waiters: a
             * demand reader that waited on it reads the sector itself. */
            b->io_error=good || (flags&BLKDEV_FAILFAST) ? 0 : e;
            if (!good || b->invalid) unhash(c,b); else memcpy(b->data,(uint8_t *)buf+j*ss,ss);
        }
        fs_event_wake(&c->changed); i=end;
    }
    fs_lock_drop(&c->lock); return e;
}
int cache_read_run(struct block_cache *c, struct blkdev *d, uint64_t lba, uint32_t count, void *buf) {
    return read_run(c,d,lba,count,buf,0,0);
}
int cache_read_ahead(struct block_cache *c, struct blkdev *d, uint64_t lba, uint32_t count, void *sector) {
    return cache_read_around(c,d,lba,count,0,sector);
}
int cache_read_around(struct block_cache *c, struct blkdev *d, uint64_t lba, uint32_t count,
                      uint32_t before, void *sector) {
    if (!c || !d || !sector || (d->sector_size!=512 && d->sector_size!=2048) || !count ||
        count>BLKDEV_READ_BYTES/d->sector_size || before>lba) return -FS_EINVAL;
    const uint32_t ss=d->sector_size;
    int admission=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (admission) return admission;
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    int e=fs_request_check(); if (!e) e=blkdev_range(d,lba,count);
    bool hit=!e && find(c,d,lba);
    /* fx-hlis5: 2048-byte slots are an eighth of the cache (layout_for); a
     * run larger than half of them would not stay cached for the demand
     * reads that follow. FAT's 512-byte runs keep their f1-39 bound. */
    unsigned pool=ss==2048 ? c->slots[1]/2 : BLKDEV_READ_BYTES/ss;
    fs_lock_drop(&c->lock);
    if (e) return e;
    unsigned limit = cache_read_limit() / ss;
    if (limit>pool) limit=pool;
    if (limit>BLKDEV_READ_BYTES/ss) limit=BLKDEV_READ_BYTES/ss;
    if (!limit) limit=1;
    /* Center only after applying policy and slot limits. Always test hits
     * and retry errors at the demand LBA, even if the prefix is cold. */
    if (before>limit/2) before=limit/2;
    if (count>limit-before) count=limit-before;
    count+=before;
    if (hit || count==1) return cache_read(c,d,lba,sector);
    /* Bounded to the already qualified transport workspace size. Failure
     * preserves the demand-read path and never changes the write gate. */
    void *run=fs_contig_alloc((size_t)count*ss);
    if (!run) return cache_read(c,d,lba,sector);
    /* fx-ataerr round 2: the sectors around the demanded one are read-ahead
     * (Linux fs/buffer.c __breadahead and mm/readahead.c submit REQ_RAHEAD,
     * which is never retried): the run is failfast. When it fails, the
     * demanded sector is read on its own with the full retry budget, as
     * __bread_slow and filemap_read_folio read a buffer or folio the
     * read-ahead left not up to date; a sector the run completed before its
     * error is a cache hit. */
    bool device_error;
    e=read_run(c,d,lba-before,count,run,BLKDEV_FAILFAST,&device_error);
    if (!e) memcpy(sector,(uint8_t *)run+before*ss,ss);
    fs_contig_free(run,(size_t)count*ss);
    /* Only after a device error on the same medium and cache epoch: a
     * medium change or an invalidation fails the request as before. */
    if (e==-FS_EIO && device_error && !fs_request_check()) e=cache_read(c,d,lba,sector);
    return e;
}
static int write_batch(struct block_cache *, struct blkdev *, uint32_t *);
static int flush_device(struct block_cache *, struct blkdev *);
/* Reservation credits cover each pinned clean slot exactly once. Cleaning a
 * published slot restores its credit; publishing consumes it. Dirty slots
 * continue to count against the ordinary debt, even after release. */
static int reservation_status(struct cache_reservation *r, struct cache_device **out) {
    struct cache_device *s=device(r->cache,r->dev);
    if (out) *out=s;
    if (!current(s,r->dev,r->epoch,r->generation)) return -FS_EIO;
    return s->error;
}
static void release_locked(struct cache_reservation *r) {
    struct block_cache *c=r->cache;
    struct cache_device *s=device(c,r->dev);
    bool same=s && s->epoch==r->epoch;
    if (same) { c->reserved_bytes-=r->unassigned; s->reserved_bytes-=r->unassigned; }
    for (unsigned i=0;i<r->count;i++) {
        struct cache_block *b=r->blocks[i]; if (!b) continue;
        if (!b->invalid && !b->dirty) {
            c->reserved_bytes-=b->sector_size;
            if (same) s->reserved_bytes-=b->sector_size;
        }
        b->pins=0;
        if (b->phased && !b->phase_used) phase_release(c,b);
        if (b->invalid && !b->busy) { clean(c,b); unhash(c,b); }
        /* Filled from an image but never published: the bytes were never
         * accepted, so the slot must not survive as a clean cached copy. */
        else if ((r->filled&(1u<<i)) && !b->busy) { clean(c,b); unhash(c,b); }
    }
    memset(r,0,sizeof(*r)); fs_event_wake(&c->changed);
}
int cache_reserve(struct block_cache *c, struct blkdev *d,
                  const struct cache_reserve_sector *set, unsigned count, struct cache_reservation *r) {
    if (!c || !d || !set || !r || !count || count>CACHE_RESERVE_MAX) return -FS_EINVAL;
    memset(r,0,sizeof(*r));
    if (!blkdev_durable(d)) return -FS_EROFS;
    uint32_t bytes=count*d->sector_size;
    if (bytes>2*c->dirty_budget) return -FS_ENOSPC;
    unsigned sorted[CACHE_RESERVE_MAX];
    for (unsigned i=0;i<count;i++) {
        int e=blkdev_range(d,set[i].lba,1); if (e) return e;
        unsigned j=i;
        while (j && set[sorted[j-1]].lba>set[i].lba) { sorted[j]=sorted[j-1]; j--; }
        if (j && set[sorted[j-1]].lba==set[i].lba) return -FS_EINVAL;
        sorted[j]=i;
    }
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (e) return e;
    struct cache_device *s=device(c,d);
    if (!s) { fs_lock_drop(&c->lock); return -FS_ENOSPC; }
    *r=(struct cache_reservation){.cache=c,.dev=d,.generation=d->media_generation,.epoch=s->epoch,.count=count};
    /* The hot path bypasses get(), including its parent-view refresh.
     * Admission owns no namespace lock; refresh here, then validate the
     * identity captured before it, before either path can pin any bytes. */
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    e=reservation_status(r,0);
    if (!e) e=blkdev_range(d,set[0].lba,1);
    if (!e && !d->read) e=-FS_EINVAL;
    if (e) { memset(r,0,sizeof(*r)); fs_lock_drop(&c->lock); return e; }
    /* fx-is5hl: a metadata version often rewrites only resident dirty FAT,
     * directory or FSInfo sectors. It consumes no new dirty credits. Pin
     * the complete set atomically before any sleep; the general admission
     * below still owns cold/clean, busy, conflicting and barrier cases.
     * This also prevents a hot rewrite from driving unrelated writeback. */
    bool resident=!reservation_status(r,0) && !s->barrier_active;
    for (unsigned i=0;resident && i<count;i++) {
        struct cache_block *b=find(c,d,set[i].lba);
        resident=b && b->dirty && !b->busy && !b->pins && !b->invalid;
        r->blocks[i]=b;
    }
    if (resident) {
        for (unsigned i=0;i<count;i++) {
            struct cache_block *b=r->blocks[i]; b->pins=1;
            if (set[i].snapshot) memcpy(set[i].snapshot,b->data,d->sector_size);
        }
        fs_lock_drop(&c->lock); return 0;
    }
    memset(r->blocks,0,sizeof(r->blocks));
    /* Admission may assist a stalled writer, but never owns a VFS guard.
     * No credit-only deadlock: a competing reservation may be retried. */
    while (!(e=reservation_status(r,0)) &&
           (c->dirty_bytes+c->phase_bytes+c->reserved_bytes+bytes>2*c->dirty_budget ||
            s->dirty_bytes+s->phase_bytes+s->reserved_bytes+bytes>2*c->dirty_budget)) {
        if ((e=fs_request_check())) break;
        struct cache_device *debt=0;
        for (unsigned i=0;i<CACHE_DEVICES;i++) if (c->devices[i].dirty_bytes && !c->devices[i].error) {
            debt=&c->devices[i]; break;
        }
        if (!debt) { e=-FS_EAGAIN; break; }
        uint32_t flushed=0;
        { struct cost_probe *cost=fs_cost(); if (cost) cost->inline_batches++; } /* fx-q3io */
        /* fx-dosclose round 2: a recorded write fault is the lazy writer's
         * debt, not this producer's error; each attempt counts toward the
         * sector's abandonment, so the loop stays finite. */
        e=fault_absorb(debt,write_batch(c,debt->dev,&flushed));
        if (e) break;
        if (!flushed) {
            if (debt->ordered_pending) e=fault_absorb(debt,barrier(c,debt->dev,0,0,false));
            else wait_changed(c,CACHE_CLEAN_WAIT_MS);
            if (e) break;
        }
    }
    if (!e) {
        c->reserved_bytes+=bytes; s->reserved_bytes+=bytes; r->unassigned=bytes;
        for (unsigned k=0;k<count;k++) {
            unsigned i=sorted[k]; struct cache_block *b=0;
            for (;;) {
                bool fresh=false;
                if ((e=reservation_status(r,0)) || (e=get(c,d,set[i].lba,!set[i].fill,&b,&fresh))) break;
                /* A miss with a fill image is hashed without a read and is
                 * filled before the lock can drop: never visible unfilled.
                 * A resident slot keeps its bytes until publication. */
                if (set[i].fill && fresh) { memcpy(b->data,set[i].fill,d->sector_size); r->filled|=1u<<i; }
                if ((e=reservation_status(r,0))) break;
                if (!b->pins) break;
                e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE); if (e) break;
            }
            if (e) break;
            b->pins=1; r->blocks[i]=b; r->unassigned-=d->sector_size;
            if (b->dirty) { c->reserved_bytes-=d->sector_size; s->reserved_bytes-=d->sector_size; }
            if (set[i].snapshot) memcpy(set[i].snapshot,b->data,d->sector_size);
        }
    }
    if (e) release_locked(r);
    fs_lock_drop(&c->lock); return e;
}
int cache_reserve_ordered(struct block_cache *c, struct blkdev *d,
                          const struct cache_reserve_sector *set, unsigned count,
                          struct cache_reservation *r, enum cache_ordered_stage stage) {
    if (!c || !d || !set || !r || !count || count>CACHE_RESERVE_MAX) return -FS_EINVAL;
    bool prepare=stage==CACHE_INIT, prepared=stage==CACHE_PREPARED;
    if (prepare || prepared) stage=CACHE_DATA;
    if (stage<CACHE_RETIRE || stage>CACHE_HINT || d->sector_size!=512) return -FS_EINVAL;
    for (;;) {
        int e=cache_reserve(c,d,set,count,r); if (e) return e;
        fs_lock_take(&c->lock);
        struct cache_device *s=0; e=reservation_status(r,&s);
        unsigned needed=0;
        if (!e && (s->barrier_active || s->barrier_pending)) e=-FS_EAGAIN;
        if (!e && (stage!=CACHE_DATA || prepare || prepared)) for (unsigned i=0;i<count;i++) if (!r->blocks[i]->phased) needed+=CACHE_HINT-1;
        if (!e && needed*512u+count*512u>2*c->dirty_budget) e=-FS_ENOSPC;
        if (!e && (c->dirty_bytes+c->reserved_bytes+c->phase_bytes+needed*512u>2*c->dirty_budget ||
                    s->dirty_bytes+s->reserved_bytes+s->phase_bytes+needed*512u>2*c->dirty_budget)) e=-FS_EAGAIN;
        struct cache_block *spare[CACHE_RESERVE_MAX*(CACHE_HINT-1)];
        unsigned available=0, work=0;
        if (!e) for (struct cache_block *b=first_block(c);b && available<needed;b=next_block(c,b)) {
            if (b->capacity==512 && !b->dirty && !b->pins && !b->busy && !b->waiters && !b->lost && !page_pinned(b->data)) {
                b->pins=1; spare[available++]=b;
            }
            scan_service(&work);
        }
        if (!e && available<needed) e=-FS_EAGAIN;
        if (e) while (available) spare[--available]->pins=0;
        if (!e && needed) for (unsigned i=0;i<count;i++) {
            struct cache_block *b=r->blocks[i]; if (b->phased) continue;
            b->phased=true; b->phase=0;
            for (unsigned j=1;j<CACHE_HINT;j++) {
                struct cache_block *p=spare[--available];
                unhash(c,p); memcpy(p->data,b->data,512);
                p->hash_next=b->phase; b->phase=p;
                c->phase_bytes+=512; s->phase_bytes+=512;
            }
            if (b->dirty) {
                /* Dirty bytes taken into the phase chain are ordered debt: without
                 * ordered_pending the next barrier starts at HINT, never writes this
                 * block, then cleans it and records it durable (fx-logonstall r1 F1). */
                unsigned held=b->ordered_stage ? b->ordered_stage : CACHE_DATA;
                b->phase_pending=b->phase_used=(uint16_t)(1u<<held);
                ordered_accept(c,s,b,held);
            }
        }
        if (c->phase_bytes>c->phase_peak) c->phase_peak=c->phase_bytes;
        if (!e) { r->ordered_stage=(uint8_t)(prepare ? CACHE_INIT : stage); r->prepared=prepared; fs_lock_drop(&c->lock); return 0; }
        release_locked(r);
        if (e==-FS_EAGAIN && s && s->barrier_active) {
            /* fx-logonstall (T23 boot 194): wait for the whole barrier,
             * holding no pins, before reserving again. One poll per
             * reservation (reserve, release, pause) woke c->changed on
             * every release: about once a millisecond for as long as the
             * barrier lasted, each wake rousing the storage writer parked
             * in cache_reservation_wait, while this caller kept drive C's
             * turn (a nosuspend chunk may not give it up, fx-fatchain) and
             * lent nothing to the barrier's owner. */
            uint32_t epoch=s->epoch, generation=s->generation;
            e=0;
            while (s->barrier_active && current(s,d,epoch,generation) && !(e=barrier_join(c,s))) {}
            fs_lock_drop(&c->lock);
            if (e) return e;
            continue;
        }
        if (e==-FS_EAGAIN) {
            /* No pins or namespace guard survive this early finite checkpoint.
             * A small/full cache drains existing debt before accepting more. */
            bool progress=false;
            for (unsigned i=0;i<CACHE_DEVICES && !progress;i++) {
                struct cache_device *debt=&c->devices[i];
                if (!debt->dev || debt->barrier_active || debt->error) continue;
                if (debt->ordered_pending || debt->barrier_pending) {
                    e=fault_absorb(debt,barrier(c,debt->dev,0,0,debt->barrier_pending)); progress=true;
                } else if (debt->dirty_bytes) {
                    /* fx-dosclose round 2: an absorbed fault advanced the
                     * failed sector's attempts: progress, never a loop. */
                    uint32_t flushed=0; int w=write_batch(c,debt->dev,&flushed);
                    e=fault_absorb(debt,w); progress=flushed!=0 || (w && !e);
                }
            }
            if (!progress && !e) e=-FS_ENOMEM;
            if (!progress && e==-FS_EAGAIN) e=-FS_ENOMEM;
        }
        fs_lock_drop(&c->lock);
        if (e && e!=-FS_EAGAIN) return e;
    }
}
/* Entry ranges are bits relative to lba, so FAT12's split entry and reserved
 * FAT32 high nibble keep their exact ownership. No transport or allocation. */
bool cache_reclaim_held(struct block_cache *c, struct blkdev *d, uint64_t lba, unsigned bit, unsigned bits) {
    bool held=false; fs_lock_take(&c->lock);
    /* fx-pagergrow: one lookup per block (a FAT32 entry's 28 bits share
     * one); the free-cluster search asks this for every candidate. */
    struct cache_block *b=0; uint64_t looked=UINT64_MAX;
    for (unsigned i=0;i<bits;i++) {
        unsigned at=bit+i;
        if (lba+at/4096!=looked) { looked=lba+at/4096; b=find(c,d,looked); }
        if (b && b->phased && (b->phase_used&(1u<<CACHE_RECLAIM)) &&
            ((phase_data(b,CACHE_DIRECTORY)[(at%4096)/8]>>(at%8))&1)) { held=true; break; }
    }
    fs_lock_drop(&c->lock); return held;
}
static uint32_t phase_entry(struct block_cache *c,struct blkdev *d,uint64_t fat,uint32_t cl,unsigned type,bool before) {
    uint32_t off=type==12 ? cl+cl/2 : cl*(type/8), value=0;
    unsigned n=type==32 ? 4 : 2;
    for (unsigned i=0;i<n;i++) {
        struct cache_block *b=find(c,d,fat+(off+i)/512);
        if (!b) continue;
        const uint8_t *p=before && b->phased ? phase_data(b,CACHE_DIRECTORY) : b->data;
        value|=(uint32_t)p[(off+i)%512]<<(8*i);
    }
    return type==12 ? (value>>(cl&1 ? 4 : 0))&4095 : type==32 ? value&0x0fffffff : value;
}
uint32_t cache_pending_frees(struct block_cache *c, struct blkdev *d, uint64_t fat, uint32_t clusters, unsigned type) {
    uint32_t pending; fs_lock_take(&c->lock);
    unsigned work=0;
rescan:
    pending=0;
    uint32_t moves=c->dirty_moves;
    for (unsigned list=0;list<2;list++) for (struct cache_block *b=c->dirty_lru[list].oldest;b;b=b->next) {
        if (b->dev==d && b->phased && (b->phase_used&(1u<<CACHE_RECLAIM)) && b->lba>=fat) {
            uint64_t start=(b->lba-fat)*4096;
            unsigned stride=type==32 ? 32 : type;
            uint64_t first=(start+stride-1)/stride, last=(start+4095)/stride;
            for (uint64_t cl=first;cl<=last && cl<clusters+2;cl++) if (cl>=2) {
                if (phase_entry(c,d,fat,(uint32_t)cl,type,true) && !phase_entry(c,d,fat,(uint32_t)cl,type,false)) pending++;
                scan_service(&work);
                if (c->dirty_moves!=moves) goto rescan;
            }
        }
        scan_service(&work);
        if (c->dirty_moves!=moves) goto rescan;
    }
    fs_lock_drop(&c->lock); return pending;
}
int cache_publish(struct cache_reservation *r, const struct cache_image *images, unsigned count, uint64_t dependency) {
    if (!r || !r->cache || !images || !count || count>r->count) return -FS_EINVAL;
    uint32_t seen=0;
    for (unsigned i=0;i<count;i++) {
        if (!images[i].data || images[i].slot>=r->count || (seen&(1u<<images[i].slot))) return -FS_EINVAL;
        seen|=1u<<images[i].slot;
    }
    struct block_cache *c=r->cache;
    /* Queue for metadata in the established VFS -> cache order, with the
     * plain FIFO take as cache_peek does. A try-lock here livelocks two
     * native FIFO publishers: each retry's cache_reservation_wait serves
     * the other's queued ticket, so neither following try-lock can succeed.
     * The request-scoped take would check the request's deadline and poll
     * with sleeps while this caller holds the namespace lock (review of the
     * T23 fix). No device/credit/pin/barrier wait happens under this lock;
     * those still return EAGAIN below. */
    fs_lock_take(&c->lock);
    struct cache_device *s; int e=reservation_status(r,&s);
    if (!e && (dependency>s->accepted || r->unassigned)) e=-FS_EINVAL;
    if (!e && (s->barrier_active || s->barrier_pending || s->durable<dependency || s->durable<r->published)) e=-FS_EAGAIN;
    for (unsigned i=0;!e && i<count;i++) {
        struct cache_block *b=r->blocks[images[i].slot];
        if (!b || !b->pins || b->invalid || b->dev!=r->dev || b->generation!=r->generation) e=-FS_EIO;
        else if (b->busy || (!r->ordered_stage && b->phase_used)) e=-FS_EAGAIN;
    }
    if (!e && (s->frontier==UINT64_MAX || s->accepted>UINT64_MAX-count)) e=-FS_EIO;
    if (!e) {
        uint64_t hint=r->ordered_stage && s->ordered_pending ? s->ordered_group : r->group_hint;
        uint64_t group=hint && hint==s->frontier ? hint : ++s->frontier;
        for (unsigned i=0;i<count;i++) {
            struct cache_block *b=r->blocks[images[i].slot];
            if (!r->ordered_stage && b->phased && !b->phase_used) phase_release(c,b);
            unsigned stage=r->ordered_stage==CACHE_INIT ? (b->prepared ? CACHE_NAMES : CACHE_DATA) : r->ordered_stage;
            unsigned accepted=phase_publish(b,images[i].data,stage ? stage : CACHE_DIRECTORY);
            if (stage) stage=accepted;
            if (!b->phased) b->order=group;
            if (r->prepared) b->prepared=true;
            if (r->metadata&(1u<<images[i].slot)) b->meta=true;   /* fx-dosclose round 3 */
            if (stage) ordered_accept(c,s,b,stage);
            r->filled&=~(1u<<images[i].slot);
            if (!b->dirty) {
                b->since=fs_now_ms();
                if (!s->dirty_bytes) s->oldest=b->since;
                c->reserved_bytes-=b->sector_size; s->reserved_bytes-=b->sector_size;
                c->dirty_bytes+=b->sector_size; s->dirty_bytes+=b->sector_size;
                schedule_writeback(c,b->since+cache_dirty_age());
            }
            mark_dirty(c,b);
        }
        s->accepted+=count; s->buffered_completions+=count;
        r->published=s->accepted; r->group=group; r->dependency=dependency;
        if (s->dirty_bytes+s->phase_bytes>=c->dirty_budget) budget_wake(c,s);
    }
    fs_lock_drop(&c->lock); return e;
}
/* f1-89 read-set validation: copy a resident, settled sector. Never waits,
 * fills, touches the LRU or issues I/O; absent or being filled is EAGAIN.
 * A dirty block under write-back is busy but its bytes are stable (every
 * writer waits for busy), so it is readable here. */
int cache_peek(struct block_cache *c, struct blkdev *d, uint64_t lba, void *out) {
    if (!c || !d || !out) return -FS_EINVAL;
    fs_lock_take(&c->lock);
    struct cache_block *b=find(c,d,lba);
    int e=b && (!b->busy || b->dirty) && !b->invalid ? 0 : -FS_EAGAIN;
    if (!e) memcpy(out,b->data,d->sector_size);
    fs_lock_drop(&c->lock); return e;
}
/* One cache hold for a small piece of one cluster. Use the same settled
 * block rule as cache_peek, including dirty writeback and invalidation. */
int cache_peek_fat(struct block_cache *c, struct blkdev *d, uint64_t lba, uint64_t pos,
                   void *relay, unsigned bytes, unsigned *miss, struct cache_stream *stream, uint32_t *window) {
    if (!c || !d || d->sector_size!=512 || bytes>CACHE_PEEK_BYTES || !relay || !miss ||
        (stream && (!window || (stream->cache && stream->cache!=c)))) return -FS_EINVAL;
    uint8_t *dst=relay;
    unsigned offset=(unsigned)pos%512, left=bytes;
    int e=0;
    fs_lock_take(&c->lock);
    struct cache_block *used[CACHE_PEEK_BYTES/512+1];
    unsigned count=0;
    for (unsigned i=0;left;i++) {
        struct cache_block *b=find(c,d,lba+i);
        if (!b || (b->busy && !b->dirty) || b->invalid) {
            *miss=i; e=-FS_EAGAIN; break;
        }
        unsigned n=512-offset; if (n>left) n=left;
        if (stream) used[count++]=b;
        memcpy(dst,b->data+offset,n);
        dst+=n; left-=n; offset=0;
    }
    /* A failed probe is retried by the blocking path. It neither cancelled
     * the stream nor consumed the prefix. Credit a complete hit just once,
     * including speculative tags, so the writer can refill the window. */
    if (stream && !e) {
        stream_begin_locked(c,stream,d,pos);
        for (unsigned i=0;i<count;i++) prefetch_finish(c,used[i],true);
        *window=stream_end_locked(stream,pos,bytes,true);
    }
    fs_lock_drop(&c->lock); return e;
}
int cache_reservation_wait(struct cache_reservation *r) {
    if (!r || !r->cache) return -FS_EINVAL;
    struct block_cache *c=r->cache;
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (e) return e;
    struct cache_device *s;
    while (!(e=reservation_status(r,&s))) {
        bool control=false;
        if (!r->ordered_stage) for (unsigned i=0;i<r->count;i++) control|=r->blocks[i] && r->blocks[i]->phase_used;
        if ((s->barrier_pending || control) && !s->barrier_active) { e=fault_absorb(s,barrier(c,r->dev,0,0,true)); if (e) break; }
        bool busy=s->barrier_active;
        for (unsigned i=0;i<r->count;i++) if (r->blocks[i]) busy|=r->blocks[i]->busy;
        if (!busy) break;
        if ((e=s->barrier_active ? barrier_join(c,s) : fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE))) break;
    }
    fs_lock_drop(&c->lock); return e;
}
void cache_release(struct cache_reservation *r) {
    if (!r || !r->cache) return;
    struct block_cache *c=r->cache;
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); release_locked(r); fs_lock_drop(&c->lock);
}
static int write_cached(struct block_cache *c, struct blkdev *d, uint64_t lba, const void *buf, unsigned stage, bool meta) {
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    if (!buf || !blkdev_durable(d)) return d && d->quarantined ? -FS_EQUARANTINED : -FS_EROFS;
    int admission=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (admission) return admission;
    struct cache_device *s=device(c,d); struct cache_block *b;
    int e=!s ? -FS_ENOSPC : s->error;
    uint32_t generation=d->media_generation, epoch=s ? s->epoch : 0;
    if (!e && s->barrier_pending) e=fault_absorb(s,barrier(c,d,0,0,true));
    if (!e && !current(s,d,epoch,generation)) e=-FS_EIO;
    if (!e && c->writer_online && s->dirty_bytes+s->phase_bytes>2*c->dirty_budget) {
        uint32_t start=fs_now_ms(); c->writer_waits++;
        uint32_t progress=start, previous=s->dirty_bytes; bool assist=false;
        while (!(e=fs_request_check()) && !s->error && s->epoch==epoch && generation==d->media_generation && !d->quarantined &&
               s->dirty_bytes+s->phase_bytes>=c->dirty_budget && c->writer_online) {
            request_writeback(c,s);
            if (assist) {
                /* The shared service may be waiting for this caller's volume
                 * to drain a boot log. Make progress on our own debt instead
                 * of retaining that reservation while waiting indefinitely. */
                uint32_t flushed=0; e=fault_absorb(s,write_batch(c,d,&flushed));
                if (!e && flushed && !s->ordered_pending) e=fault_absorb(s,flush_device(c,d));
                if (!e && !flushed && s->ordered_pending) e=fault_absorb(s,barrier(c,d,0,0,false));
                if (e) break;
                if (!flushed) wait_changed(c,CACHE_CLEAN_WAIT_MS);
            } else {
                wait_changed(c,CACHE_CLEAN_WAIT_MS);
                if (s->dirty_bytes<previous) { previous=s->dirty_bytes; progress=fs_now_ms(); }
                else if ((uint32_t)(fs_now_ms()-progress)>=CACHE_CLEAN_WAIT_MS) assist=true;
            }
            if (c->refresh) c->refresh(c->refresh_ctx,d);
        }
        uint32_t ms=fs_now_ms()-start; c->writer_wait_ms+=ms;
        if (ms>c->max_writer_wait_ms) c->max_writer_wait_ms=ms;
        if (!e) e=s->error;
        if (!e && (s->epoch!=epoch || generation!=d->media_generation || d->quarantined)) e=-FS_EIO;
    }
retry_slot:
    if (!e) e=get(c,d,lba,false,&b,0);
    s=device(c,d);
    if (!e && (!s || epoch!=s->epoch || generation!=d->media_generation || d->quarantined)) {
        if (!b->dirty) unhash(c,b);
        e=-FS_EIO;
    }
    /* get/throttle may sleep. Do not publish bytes into a captured barrier.
     * Reacquire the slot after waiting: it may have been evicted meanwhile. */
    while (!e && (s->barrier_active || b->pins)) {
        e=s->barrier_active ? barrier_join(c,s) : fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
        if (e) break;
        if (!current(s,d,epoch,generation)) e=-FS_EIO;
        else if (s->error) e=s->error;
        else if (!s->barrier_active) e=get(c,d,lba,false,&b,0);
    }
    if (!e && !current(s,d,epoch,generation)) e=-FS_EIO;
    /* Ordinary writers cannot spend a transaction's promised clean credits.
     * Re-fetch after every sleep; their earlier slot was not pinned. */
    if (!e && !b->dirty && (c->reserved_bytes || s->reserved_bytes) &&
           (c->dirty_bytes+c->phase_bytes+c->reserved_bytes+d->sector_size>2*c->dirty_budget ||
            s->dirty_bytes+s->phase_bytes+s->reserved_bytes+d->sector_size>2*c->dirty_budget)) {
        e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
        if (!e && !current(s,d,epoch,generation)) e=-FS_EIO;
        if (!e) goto retry_slot;
    }
    if (!e && !stage && b->phased) {
        e=barrier(c,d,0,0,true);
        if (!e) goto retry_slot;
    }
    if (!e && s->accepted==UINT64_MAX) e=remember(c,d,-FS_EIO);
    if (!e) {
        s->accepted++; s->buffered_completions++;
        phase_publish(b,buf,stage ? stage : CACHE_DIRECTORY);
        if (!b->phased) b->order=s->frontier;
        if (meta) b->meta=true;   /* fx-dosclose round 3 */
        if (stage) ordered_accept(c,s,b,stage);
        if (!b->dirty) {
            b->since=fs_now_ms();
            if (!s->dirty_bytes) s->oldest=b->since;
            s->dirty_bytes+=d->sector_size; c->dirty_bytes+=d->sector_size;
            schedule_writeback(c,b->since+cache_dirty_age());
        }
        mark_dirty(c,b);
        if (s->dirty_bytes+s->phase_bytes>=c->dirty_budget) budget_wake(c,s);
    }
    fs_lock_drop(&c->lock); return e;
}
int cache_write(struct block_cache *c, struct blkdev *d, uint64_t lba, const void *buf) {
    return write_cached(c,d,lba,buf,0,false);
}
static int write_ordered(struct block_cache *c, struct blkdev *d, uint64_t lba,
                         const void *buf, enum cache_ordered_stage stage, bool meta) {
    if (stage<CACHE_RETIRE || stage>CACHE_PREPARED) return -FS_EINVAL;
    if (stage==CACHE_DATA) return write_cached(c,d,lba,buf,stage,meta);
    struct cache_reserve_sector set={.lba=lba}; struct cache_reservation r;
    int e=cache_reserve_ordered(c,d,&set,1,&r,stage);
    if (e) return e;
    r.metadata=meta ? 1u : 0u;
    struct cache_image image={0,buf};
    do { e=cache_publish(&r,&image,1,0); if (e==-FS_EAGAIN) e=cache_reservation_wait(&r); else break; } while (!e);
    cache_release(&r); return e;
}
int cache_write_ordered(struct block_cache *c, struct blkdev *d, uint64_t lba,
                         const void *buf, enum cache_ordered_stage stage) {
    return write_ordered(c,d,lba,buf,stage,false);
}
int cache_write_metadata(struct block_cache *c, struct blkdev *d, uint64_t lba, const void *buf, unsigned stage) {
    return stage ? write_ordered(c,d,lba,buf,(enum cache_ordered_stage)stage,true) : write_cached(c,d,lba,buf,0,true);
}
static void select_dirty(struct block_cache *c, struct blkdev *d, struct cache_block *b,
                         struct cache_block **blocks, unsigned *count, unsigned limit)
{
    if (b->dev!=d || !b->dirty || b->invalid || b->busy || b->waiters) return;
    if (!stage_ready(device(c,d),b)) return;
    unsigned n=*count, at=0;
    while (at<n && blocks[at]->lba<b->lba) at++;
    if (at>=limit) return;
    if (n<limit) n++;
    else {
        struct cache_block *old=blocks[n-1]; old->busy=false;
        if (old->invalid) { clean(c,old); unhash(c,old); old->io_error=-FS_EIO; }
    }
    for (unsigned j=n-1;j>at;j--) blocks[j]=blocks[j-1];
    blocks[at]=b; b->busy=true; *count=n;
}
/* A bounded selection in LBA order. Pins every selected block before any
 * unlock; bytes are immutable until that reservation is completed. The
 * preallocated bounce buffer lets discontiguous cache pages share commands.
 * Cache lock held on entry/return, never during a transport or timed wait. */
static int write_batch(struct block_cache *c, struct blkdev *d, uint32_t *flushed) {
    struct cache_device *s=device(c,d); if (!s) return -FS_ENOSPC;
    if (s->error) return s->error;
    uint32_t generation=d->media_generation, epoch=s->epoch;
    while (c->batch_busy) { int e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE); if (e) return e; }
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    /* The buffer wait may outlive this media or even reuse its device slot.
     * An old barrier must not borrow a replacement device's dirty count. */
    if (s->dev!=d || s->epoch!=epoch || generation!=d->media_generation) return -FS_EIO;
    if (s->error) return s->error;
    if (!blkdev_durable(d)) return remember(c,d,d->quarantined ? -FS_EQUARANTINED : -FS_EROFS);
    struct cache_block *blocks[CACHE_WRITEBACK_BLOCKS]; unsigned n=0;
    unsigned work=0;
    c->batch_busy=true;
    unsigned limit=c->writeback_buffer ? c->writeback_pages*4096u/d->sector_size : 1;
    if (limit>CACHE_WRITEBACK_BLOCKS) limit=CACHE_WRITEBACK_BLOCKS;
    /* fx-w32write: the dirty lists only, lowest LBAs first as before. The
     * former 32-slot newest-first fast path fell back to a walk of every
     * descriptor (57,288 slots in the trial cache) for each batch of at most
     * 64 blocks: about two such walks per 64 KiB FAT write. The cache lock is
     * a sleeping reservation held across service; a removal from a dirty list
     * seen meanwhile restarts that list (selected slots are busy and are not
     * taken twice). Slots dirtied after the walk began wait for the next
     * batch. Selected slots are busy until transport/cancel. */
    for (unsigned list=0;list<2;list++) {
        uint32_t moves; struct cache_block *last;
    restart:
        moves=c->dirty_moves; last=c->dirty_lru[list].newest;
        for (struct cache_block *b=c->dirty_lru[list].oldest,*next;b;b=next) {
            if (s->epoch!=epoch || s->dev!=d || generation!=d->media_generation || s->error) goto cancelled;
            c->writeback_visits++;
            select_dirty(c,d,b,blocks,&n,limit);
            next=b==last ? 0 : b->next;
            scan_service(&work);
            if (c->dirty_moves!=moves) goto restart;
        }
    }
    if (!n) { c->batch_busy=false; return 0; }  /* lock held throughout: nobody saw batch_busy (fx-logonstall r1 F2) */
    for (unsigned i=0;i<n;i++) {
        if (blocks[i]->invalid || blocks[i]->generation!=generation) goto cancelled;
        int e=blkdev_range(d,blocks[i]->lba,1); if (e) { remember(c,d,e); goto cancelled; }
    }
    for (unsigned i=0;i<n;i++) {
        blocks[i]->busy=true;
        if (c->writeback_buffer) memcpy(c->writeback_buffer+i*d->sector_size,phase_data(blocks[i],s->ordered_drain),d->sector_size);
    }
    int result=0, fault=0; unsigned completed=0;
    bool isolate=s->isolate, abandoned=false;
    for (unsigned i=0;i<n;) {
        unsigned end=i+1;
        /* fx-dosclose round 2: after a fault, one sector per command, so a
         * retry finds the failing sector and writes every healthy one. */
        if (c->writeback_buffer && !isolate) while (end<n && blocks[end]->lba==blocks[end-1]->lba+1 &&
            (blocks[end]->phased ? s->ordered_group : blocks[end]->order)==(blocks[i]->phased ? s->ordered_group : blocks[i]->order)) end++;
        if (c->refresh) c->refresh(c->refresh_ctx,d);
        int e=s->error;
        if (!e && (s->epoch!=epoch || generation!=d->media_generation || d->quarantined)) e=-FS_EIO;
        for (unsigned j=i;j<end;j++) if (blocks[j]->invalid) e=-FS_EIO;
        if (!e) {
            const void *data=c->writeback_buffer ? c->writeback_buffer+i*d->sector_size : phase_data(blocks[i],s->ordered_drain);
            uint64_t lba=blocks[i]->lba;
            uint64_t order=blocks[i]->phased ? s->ordered_group : blocks[i]->order;
            uint32_t done=0;
            fs_lock_drop(&c->lock); e=blkdev_request_ex(d,BLK_WRITE,lba,end-i,(void *)data,BLK_BACKGROUND,order,0,&done); (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
            if (c->refresh) c->refresh(c->refresh_ctx,d);
            bool stale=s->epoch!=epoch || generation!=d->media_generation || d->quarantined;
            if (!e && stale) e=-FS_EIO;
            for (unsigned j=i;j<end;j++) if (blocks[j]->invalid) e=-FS_EIO;
            /* fx-ataerr round 2: the sectors a failed multi-sector write
             * completed before its bad sector reached the medium (Linux
             * scsi_io_completion good_bytes): they are clean, the batch
             * goes on from the failing sector. */
            if (e && done && !stale && done<end-i) {
                for (unsigned j=i;j<i+done;j++) {
                    if (blocks[j]->invalid) { clean(c,blocks[j]); unhash(c,blocks[j]); blocks[j]->io_error=-FS_EIO; }
                    else {
                        if (blocks[j]->phased) blocks[j]->phase_pending&=(uint16_t)~(1u<<s->ordered_drain);
                        else clean(c,blocks[j]);
                        blocks[j]->io_error=0; c->writes++; *flushed+=d->sector_size;
                    }
                    blocks[j]->busy=false;
                }
                completed=i+done; i+=done; fs_event_wake(&c->changed);
            }
        }
        if (e && fault_recoverable(s,d,e,epoch,generation)) {
            /* fx-dosclose round 3: lost metadata stays resident; with the
             * bound full the fault is no longer recoverable (sticky below). */
            if (end==i+1 && fault_final(s) && fault_resident(c,s,blocks[i])) {
                /* The mark is durable and this sector failed again: it is
                 * lost, as MS-DOS's failed buffer; the batch goes on. */
                fault_abandon(c,s,blocks[i]); blocks[i]->busy=false;
                /* Progress for every caller's loop (the dirty set shrank):
                 * a batch whose only sector was abandoned must not read as
                 * "nothing eligible" while healthy debt remains. */
                *flushed+=d->sector_size;
                completed=end; abandoned=true; fs_event_wake(&c->changed);
                i=end; continue;
            }
            if (s->recoverable) { fault=e; result=e; break; }
        }
        if (e && s->epoch==epoch && generation==d->media_generation) remember(c,d,e);
        if (e) { result=e; break; }
        for (unsigned j=i;j<end;j++) {
            if (blocks[j]->phased) blocks[j]->phase_pending&=(uint16_t)~(1u<<s->ordered_drain);
            else clean(c,blocks[j]);
            /* Phase images are cumulative: the disk now holds every change
             * a given-up earlier image carried (fx-dosclose round 3). */
            lost_release(c,blocks[j]);
            blocks[j]->io_error=0; c->writes++; *flushed+=d->sector_size;
            blocks[j]->busy=false;
        }
        /* Completed descriptors may now be read, redirtied or evicted.
         * Never dereference them again while later groups do transport. */
        completed=end; fs_event_wake(&c->changed);
        i=end;
    }
    for (unsigned i=completed;i<n;i++) {
        struct cache_block *b=blocks[i]; b->busy=false;
        if (b->invalid) { clean(c,b); unhash(c,b); b->io_error=-FS_EIO; }
    }
    if (fault) result=fault_record(c,d,s,fault,true);
    else if (!abandoned) { s->attempts=0; s->isolate=false; s->retry_wait=false; }
    c->batch_busy=false; fs_event_wake(&c->changed); return result;
cancelled:
    for (unsigned i=0;i<n;i++) {
        struct cache_block *b=blocks[i]; b->busy=false;
        if (b->invalid) { clean(c,b); unhash(c,b); b->io_error=-FS_EIO; }
    }
    c->batch_busy=false; fs_event_wake(&c->changed);
    return s->epoch==epoch && s->error ? s->error : -FS_EIO;
}
static int flush_device(struct block_cache *c, struct blkdev *d) {
    struct cache_device *s=device(c,d); if (!s) return -FS_ENOSPC;
    if (s->error) return s->error;
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    if (!current(s,d,s->epoch,s->generation)) return -FS_EIO;
    if (!blkdev_durable(d)) return remember(c,d,d->quarantined ? -FS_EQUARANTINED : -FS_EROFS);
    if (d->write_cache_state!=BLKDEV_CACHE_DISABLED) {
        uint32_t generation=d->media_generation,epoch=s->epoch;
        uint64_t frontier=s->frontier;
        fs_lock_drop(&c->lock); int e=blkdev_request(d,BLK_FLUSH,0,0,0,BLK_BACKGROUND,frontier); (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
        if (c->refresh) c->refresh(c->refresh_ctx,d);
        if (s->epoch!=epoch || generation!=d->media_generation) return -FS_EIO;
        if (!e && d->quarantined) e=-FS_EIO;
        if (e && fault_recoverable(s,d,e,epoch,generation)) {
            /* fx-dosclose round 2: a flush that keeps failing after the mark
             * is durable leaves the captured writes of unknown durability:
             * recorded as lost, the drain goes on. */
            if (fault_final(s)) { fault_loss(s); return 0; }
            return fault_record(c,d,s,e,false);
        }
        if (e) return remember(c,d,e);
    }
    return 0;
}
static void completion_record(struct cache_device *s, struct cache_completion *out) {
    if (out) *out=(struct cache_completion){.accepted=s->accepted,.durable=s->durable,
        .group=s->frontier,.buffered_completions=s->buffered_completions,
        .durable_completions=s->durable_completions,.generation=s->generation,
        .epoch=s->epoch,.error=s->error,.incomplete=s->durability_lost || s->barrier_pending || s->durable<s->accepted,
        .fault=s->fault,.fault_low=s->fault_low,.fault_high=s->fault_high};
}
/* explicit: a caller's durability request (cache_barrier_record). On a write
 * fault it retries at once instead of leaving debt to the lazy writer, so the
 * request ends with the captured frontier finished, failed sectors abandoned
 * (fx-dosclose round 2); *recorded then says the error is such a loss. */
static int barrier_run(struct block_cache *c, struct blkdev *d, struct cache_completion *out, uint64_t *bytes,
                       bool completion, bool explicit, bool *recorded) {
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    struct cache_device *s=device(c,d); if (!s) return -FS_ENOSPC;
    uint32_t epoch=s->epoch,generation=s->generation;
    uint64_t lazy_version=s->accepted;
    while (s->barrier_active && current(s,d,epoch,generation)) {
        int e=barrier_join(c,s); if (e) return e;
    }
    if (!current(s,d,epoch,generation)) return -FS_EIO;
    if (s->error) { completion_record(s,out); return s->error; }
    /* A competing checkpoint may have finished the requested batch while
     * we slept. Do not spend a second pair on its newly admitted successor. */
    if (!completion && (!s->ordered_pending || s->accepted!=lazy_version)) return 0;
    if (!blkdev_durable(d)) return remember(c,d,-FS_EROFS);
    s->barrier_active=true; s->barrier_owner=fs_task_token();
    uint64_t version=s->accepted; /* finite: write admission is frozen */
    uint32_t lost=s->lost;
    completion_record(s,out);
    int e=0;
    bool ordered=s->ordered_pending;
    if (!s->barrier_pending) s->ordered_drain=ordered ? CACHE_RETIRE : CACHE_HINT;
    while (s->ordered_drain<=CACHE_HINT) {
        if ((e=fs_request_check())) break;
        uint32_t flushed=0; e=write_batch(c,d,&flushed);
        if (bytes) *bytes+=flushed;
        /* Each failure counts one attempt; the last one abandons the sector,
         * so this retry ends. Unmarked (a cancelled mark) stops here. */
        if (e && explicit && s->marked && fault_absorb(s,e)==0 && current(s,d,epoch,generation)) continue;
        if (e) break;
        if (!current(s,d,epoch,generation)) { e=-FS_EIO; break; }
        if (!flushed) {
            /* Admission is frozen. A pass with no eligible blocks closes
             * this stage, including DATA already evicted to the device.
             * Waiters cannot manufacture a completed stage: retry them. */
            bool waiting=false;
            unsigned work=0;
            for (unsigned list=0;list<2;list++)
                for (struct cache_block *b=c->dirty_lru[list].oldest;b;b=b->next) {
                    waiting|=b->dev==d && stage_ready(s,b);
                    scan_service(&work);
                }
            if (waiting) e=fs_event_wait_request(&c->changed,&c->lock,VFS_WAIT_CACHE);
            else {
                bool hints_only=s->ordered_drain==CACHE_DIRECTORY && (s->ordered_used&(1u<<CACHE_HINT)) &&
                    !(s->ordered_used&(1u<<CACHE_RECLAIM));
                if (!hints_only && (!ordered || (s->ordered_used&(1u<<s->ordered_drain)))) e=flush_device(c,d);
                if (e && explicit && s->marked && fault_absorb(s,e)==0 && current(s,d,epoch,generation)) { e=0; continue; }
                if (!e) s->ordered_drain++;
            }
        }
        if (e) break;
        if (!current(s,d,epoch,generation)) { e=-FS_EIO; break; }
    }

    if (current(s,d,epoch,generation)) {
        if (!e) {
            /* Admission stayed frozen throughout all phases and the final
             * device flush. Only now may snapshots and reclaim holds go. */
            unsigned work=0;
            for (unsigned list=0;list<2;list++)
                for (struct cache_block *b=c->dirty_lru[list].oldest,*next;b;b=next) {
                    next=b->next;
                    if (b->dev==d && b->phased) clean(c,b);
                    scan_service(&work);
                }
            s->requested=false;
            s->durable=version; s->durable_completions++; s->barrier_pending=false;
            if (ordered) {
                s->checkpoints++;
                extern void cache_checkpoint_observer(void) __attribute__((weak));
                if (cache_checkpoint_observer) cache_checkpoint_observer();
            }
            s->ordered_tail=false; s->ordered_used=0;
            s->ordered_since=fs_now_ms();
            if (s->ordered_tail) schedule_writeback(c,s->ordered_since+cache_dirty_age());
            s->ordered_pending=false; s->ordered_bytes=0; s->ordered_group=0;
        }
        else if (fault_absorb(s,e)==0) {
            /* fx-dosclose round 2: a recorded write fault keeps its debt and
             * its phase cursor; the lazy writer retries after the backoff. */
            s->barrier_pending=true; s->requested=true;
            schedule_writeback(c,s->retry_wait ? s->retry_at : fs_now_ms());
        }
        else if (fs_error_device(e)) s->durability_lost=true;
        else {
            /* Even a timeout after the last data write owes a device flush.
             * Dirty bytes alone cannot represent that debt to the writer. */
            s->barrier_pending=true; s->requested=true;
            schedule_writeback(c,fs_now_ms()); kick_writer(c);
        }
        s->barrier_active=false; s->barrier_owner=0; completion_record(s,out);
        /* The frontier is finished, but sectors of it were given up. */
        if (!e && explicit && s->lost!=lost) {
            e=s->fault ? s->fault : -FS_EIO;
            if (recorded) *recorded=true;
        }
    } else {
        e=-FS_EIO; if (out) { out->error=e; out->incomplete=true; }
        if (s->barrier_owner==fs_task_token()) s->barrier_owner=0; /* a reused slot's new owner stays (r1 F3) */
    }
    fs_event_wake(&c->changed);
    fs_depend_release(s); /* fx-logonstall: barrier_join's lent priority ends here */
    return e ? e : fs_request_check();
}
static int barrier(struct block_cache *c, struct blkdev *d, struct cache_completion *out, uint64_t *bytes, bool completion) {
    return barrier_run(c,d,out,bytes,completion,false,0);
}
int cache_barrier_record(struct block_cache *c, struct blkdev *d, struct cache_completion *out) {
    uint32_t start=fs_now_ms(); uint64_t bytes=0;
    struct cost_probe *cost=fs_cost(); /* fx-q3io: a durable C2 barrier */
    uint8_t phase=cost_switch(cost,COST_BARRIER);
    if (out) memset(out,0,sizeof(*out));
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE);
    if (e) { if (out) { out->error=e; out->incomplete=true; } cost_switch(cost,phase); return e; }
    bool recorded=false;
    e=barrier_run(c,d,out,&bytes,true,true,&recorded);
    if (out && e) { out->error=e; out->incomplete=!recorded; out->recorded=recorded; }
    struct cache_device *s=device(c,d);
    bool log=false;
    if (s) {
        if (fs_now_ms()-s->diagnostic_start>=2000) { s->diagnostic_start=fs_now_ms(); s->diagnostic_count=0; }
        log=s->diagnostic_count++<8;
    }
    uint32_t elapsed=fs_now_ms()-start;
    fs_lock_drop(&c->lock);
    const struct vfs_request *request=fs_request_current();
    if (request && request->flush_evidence) {
        request->flush_evidence->bytes+=bytes;
        request->flush_evidence->ms+=elapsed;
    }
    extern void cache_barrier_observer(uint32_t,uint64_t,int) __attribute__((weak));
    if (cache_barrier_observer) cache_barrier_observer(elapsed,bytes,e);
    if (cost) { cost->barriers++; cost->barrier_bytes+=(uint32_t)bytes; }
    cost_switch(cost,phase);
#ifndef FS_HOST
    if (log) {
        struct fs_task_identity task=fs_request_identity(fs_request_current());
        klog_periodic("[storage] barrier task=%s#%u start_ms=%u end_ms=%u ms=%u bytes=%llu error=%d",
            task.name,task.id,start,start+elapsed,elapsed,bytes,e);
    }
#else
    (void)log;
#endif
    return e;
}
int cache_barrier(struct block_cache *c, struct blkdev *d) { return cache_barrier_record(c,d,0); }
int cache_ordered_tick(struct block_cache *c, struct blkdev *d) {
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (e) return e;
    struct cache_device *s=device(c,d);
    e=!s ? -FS_ENOSPC : s->error;
    if (!e && !s->barrier_active && ordered_due(s,fs_now_ms())) {
        /* fx-is5hl: buffered WriteFile must not become the lazy writer at
         * an age/byte boundary. Its META interval hid this synchronous
         * drain from the explicit-barrier cost counter. A live service owns
         * the checkpoint; admission still assists under actual pressure.
         * Standalone caches without a service retain their finite fallback. */
        if (c->writer_online) request_writeback(c,s);
        else e=fault_absorb(s,barrier(c,d,0,0,false));
    }
    fs_lock_drop(&c->lock); return e;
}
bool cache_lookup_version(struct block_cache *c, struct blkdev *d, uint64_t *accepted, uint32_t *epoch) {
    if (!c || !d || !accepted || !epoch || fs_request_check()) return false;
    /* A contended cache owner may itself be refreshing a CD view. Hints
     * are optional: fall back outside namespace ownership rather than wait. */
    if (!fs_lock_try_take(&c->lock)) return false;
    struct cache_device *s=device(c,d);
    /* General refresh may wait behind a transport-held CD-view mutex.
     * Only published scalars are safe under namespace ownership. Unknown
     * refresh providers decline hints until they supply that predicate. */
    bool valid=s && !s->error && current(s,d,s->epoch,d->media_generation) &&
        (c->lookup_current ? c->lookup_current(c->refresh_ctx,d) : !c->refresh) && !fs_request_check();
    if (valid) { *accepted=s->accepted; *epoch=s->epoch; }
    fs_lock_drop(&c->lock); return valid;
}
int cache_completion(struct block_cache *c, struct blkdev *d, struct cache_completion *out) {
    if (!out || !d) return -FS_EINVAL;
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (e) return e;
    struct cache_device *s=device(c,d); e=s ? 0 : -FS_ENOSPC;
    if (s) { completion_record(s,out); if (!current(s,d,s->epoch,s->generation)) { out->error=-FS_EIO; out->incomplete=true; e=-FS_EIO; } }
    fs_lock_drop(&c->lock); return e;
}
int cache_group_begin(struct block_cache *c, struct blkdev *d, uint64_t *group) {
    if (!d || !group) return -FS_EINVAL;
    int e=fs_lock_take_request(&c->lock,VFS_WAIT_CACHE); if (e) return e;
    struct cache_device *s=device(c,d); e=s ? 0 : -FS_ENOSPC;
    if (!e) {
        uint32_t epoch=s->epoch,generation=s->generation;
        while (s->barrier_active && current(s,d,epoch,generation) && !e)
            e=barrier_join(c,s);
        if (!e) {
            if (!current(s,d,epoch,generation)) e=-FS_EIO;
            else if (s->error) e=s->error;
            else if (s->frontier==UINT64_MAX) e=remember(c,d,-FS_EIO);
            else *group=++s->frontier;
        }
    }
    fs_lock_drop(&c->lock); return e;
}
void cache_media_lost(struct block_cache *c, struct blkdev *d) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); struct cache_device *s=device(c,d);
    if (s) { s->durability_lost=true; if (!s->error) s->error=-FS_EIO; }
    fs_lock_drop(&c->lock);
    cache_invalidate(c,d,false);
}
bool cache_writeback_due(const struct block_cache *c, uint32_t now) {
    return __atomic_load_n(&c->writeback_pending,__ATOMIC_ACQUIRE) &&
        (int32_t)(now-__atomic_load_n(&c->next_writeback,__ATOMIC_ACQUIRE))>=0;
}
uint32_t cache_writer_wait_ms(const struct block_cache *c, uint32_t now, uint32_t max_ms) {
    if (__atomic_load_n(&c->writer_requested,__ATOMIC_ACQUIRE)) return 0;
    /* fx-dosdisk: queued read-ahead is the writer's work too (see
     * prefetch_owed_publish); dirty-data deadlines below may be sooner. */
    if (max_ms>CACHE_PREFETCH_RETRY_MS && __atomic_load_n(&c->prefetch_owed,__ATOMIC_ACQUIRE))
        max_ms=CACHE_PREFETCH_RETRY_MS;
    if (__atomic_load_n(&c->writeback_pending,__ATOMIC_ACQUIRE)) {
        int32_t left=(int32_t)(__atomic_load_n(&c->next_writeback,__ATOMIC_ACQUIRE)-now);
        if (left<=0) return 0;
        if ((uint32_t)left<max_ms) return (uint32_t)left;
    }
    return max_ms;
}
void cache_writer_wait(struct block_cache *c, uint32_t ms) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    /* Ordinary dirty-data publishers hold the cache lock. Explicit service
     * requests also retain their condition across wait registration. */
    __atomic_store_n(&c->writer_kick_pending,false,__ATOMIC_RELEASE);
    /* fx-idle43: housekeeping can sleep longer than dirty-data writeback.
     * Recheck under the publisher's lock before registering the event wait. */
    ms=cache_writer_wait_ms(c,fs_now_ms(),ms);
    /* wait_event checks an explicit request again after sampling its event
     * ticket. Consume only on return: this turn will service the request. */
    if (ms) wait_event(c,&c->writer_kick,ms);
    __atomic_store_n(&c->writer_requested,false,__ATOMIC_RELEASE);
    fs_lock_drop(&c->lock);
}
bool cache_writeback_report(struct block_cache *c, uint32_t now, struct cache_stats *out) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); bool report=false;
    if (!c->dirty_bytes) c->report_time=now;
    else if ((uint32_t)(now-c->report_time)>=5000) {
        c->report_time=now; stats_locked(c,out); report=true;
    }
    fs_lock_drop(&c->lock); return report;
}
/* fx-quiesce (acc-t23 B6 2bcc4822: NetSurf's unlink still in the cache when
 * the runner's QMP quit cut the power). A failed write leaves its block
 * dirty, so an erroring device keeps debt; one that lost durability or holds
 * an error after accepting writes is counted, never hidden. */
static bool quiesce_debt(const struct block_cache *c, struct cache_quiesce *q) {
    bool debt=c->dirty_bytes || c->phase_bytes;
    for (unsigned i=0;i<CACHE_DEVICES;i++) {
        const struct cache_device *s=&c->devices[i];
        if (!s->dev) continue;
        q->accepted+=s->accepted;
        if (s->durability_lost || (s->error && s->accepted) || s->lost) q->errors++;
        debt|=s->dirty_bytes || s->phase_bytes || s->barrier_active || s->barrier_pending ||
              s->ordered_pending || s->ordered_tail;
    }
    return debt;
}
uint64_t cache_quiesce_check(struct block_cache *c, uint64_t (*publish)(void *, const struct cache_quiesce *), void *arg) {
    if (!c || !publish) return 0;
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    struct cache_quiesce q={0}; uint64_t published=0;
    if (quiesce_debt(c,&q)) c->quiesce_debt=true;
    else {
        q.debt_seen=c->quiesce_debt;
        published=publish(arg,&q);
        if (published) c->quiesce_debt=false;
    }
    fs_lock_drop(&c->lock); return published;
}
int cache_writeback_tick(struct block_cache *c, uint32_t now) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); int result=0; c->tick_flushed=0;
    if (!cache_writeback_due(c,now)) { fs_lock_drop(&c->lock); return 0; }
    uint32_t start=fs_now_ms();
    for (unsigned i=0;i<CACHE_DEVICES;i++) {
        struct blkdev *d=c->devices[i].dev; if (!d) continue;
        struct cache_device *s=&c->devices[i];
        if (s->error || s->barrier_active ||
            (!s->dirty_bytes && !s->barrier_pending && !s->ordered_pending && !s->ordered_tail)) continue;
        /* fx-dosclose round 2: a write fault is retried after its backoff. */
        if (s->retry_wait) {
            if ((int32_t)(now-s->retry_at)<0) continue;
            s->retry_wait=false;
        }
        if (s->barrier_pending) {
            if (s->barrier_active) continue;
            int e=barrier(c,d,0,0,true); if (e && !result) result=e;
            continue;
        }
        if (s->ordered_pending) {
            int e=0;
            bool due=ordered_due(s,now); s->requested=false;
            if (!s->barrier_active && due) e=barrier(c,d,0,0,false);
            else if (!s->barrier_active) e=write_batch(c,d,&c->tick_flushed);
            if (e && !result) result=e;
            continue;
        }
        if (s->ordered_tail) {
            if ((uint32_t)(now-s->ordered_since)>=cache_dirty_age()) {
                int e=barrier(c,d,0,0,true); if (e && !result) result=e;
            }
            continue;
        }
        bool due=s->requested || s->dirty_bytes>=c->dirty_budget || (uint32_t)(now-s->oldest)>=cache_dirty_age();
        if (due) {
            s->requested=false;
            int e=write_batch(c,d,&c->tick_flushed);
            if (!e) e=flush_device(c,d);
            if (e && !result) result=e;
        }
    }
    __atomic_store_n(&c->writeback_pending,false,__ATOMIC_RELEASE);
    for (unsigned i=0;i<CACHE_DEVICES;i++) {
        c->devices[i].oldest=now;
        /* The foreground barrier owns this device's finite write set.
         * Keeping its old deadline due makes the P_DEVICE writer wake itself
         * without issuing anything, starving the barrier owner and audio.
         * The barrier schedules any remaining flush debt before releasing it. */
        if (c->devices[i].barrier_active) continue;
        struct cache_device *s=&c->devices[i];
        if (s->barrier_pending && !s->error) schedule_writeback(c,s->retry_wait ? s->retry_at : now);
        /* Pressure may submit all DATA before its caller publishes metadata.
         * Device-cache flush debt survives an empty dirty list. */
        if (!s->error && (s->ordered_pending || s->ordered_tail))
            schedule_writeback(c,s->retry_wait ? s->retry_at : ordered_due(s,now) ? now : s->ordered_since+cache_dirty_age());
    }
    /* fx-w32write: the dirty lists, not every descriptor; restarted as in
     * write_batch (recomputing a minimum twice is harmless). */
    unsigned work=0;
    /* fx-t31-ui: the earliest deadline of the pass is published once, after
     * the scan; schedule_writeback keeps the minimum, so one call with the
     * minimum is the same schedule as one call per dirty block. */
    uint32_t earliest=0; bool scheduled=false;
    for (unsigned list=0;list<2;list++) {
        uint32_t moves; struct cache_block *last;
    rescan:
        moves=c->dirty_moves; last=c->dirty_lru[list].newest;
        for (struct cache_block *b=c->dirty_lru[list].oldest,*next;b;b=next) {
            c->writeback_visits++;
            struct cache_device *owner=!b->invalid ? device(c,b->dev) : 0;
            if (owner && !owner->error && !owner->barrier_active) {
                if ((int32_t)(b->since-owner->oldest)<0) owner->oldest=b->since;
                uint32_t due=owner->ordered_pending ?
                    (ordered_due(owner,fs_now_ms()) ? fs_now_ms() : owner->ordered_since+cache_dirty_age()) :
                    owner->requested || owner->dirty_bytes>=c->dirty_budget ? fs_now_ms() : b->since+cache_dirty_age();
                if (owner->retry_wait && (int32_t)(due-owner->retry_at)<0) due=owner->retry_at;
                if (!scheduled || (int32_t)(due-earliest)<0) earliest=due;
                scheduled=true;
            }
            next=b==last ? 0 : b->next;
            scan_service(&work);
            if (c->dirty_moves!=moves) goto rescan;
        }
    }
    if (scheduled) schedule_writeback(c,earliest);
    uint32_t ms=fs_now_ms()-start; if (ms>c->max_flush_ms) c->max_flush_ms=ms;
    fs_lock_drop(&c->lock); return result;
}
int cache_error(struct block_cache *c, struct blkdev *d) {
    if (c->refresh) c->refresh(c->refresh_ctx,d);
    if (d && d->quarantined) return -FS_EIO;
    /* A status query must acquire and release the bookkeeping lock even
     * when its caller is cancelled. retake guarantees acquisition; it does
     * not require prior ownership and never releases a caller's lock. */
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE); struct cache_device *s=device(c,d);
    int e=s ? s->error : -FS_ENOSPC; fs_lock_drop(&c->lock); return e;
}
int cache_fault_mark(struct block_cache *c, struct blkdev *d, const struct cache_fault_mark *m) {
    if (!c || !d) return -FS_EINVAL;
    if (m && (!m->copies || m->copies>CACHE_FAULT_COPIES || !m->bytes || m->bytes>4 ||
              (unsigned)m->offset+m->bytes>512 || !m->clear || d->sector_size!=512)) return -FS_EINVAL;
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    struct cache_device *s=device(c,d); int e=s ? 0 : -FS_ENOSPC;
    if (s && m) { s->mark=*m; s->recoverable=true; }
    else if (s) {
        memset(&s->mark,0,sizeof(s->mark)); s->recoverable=false;
        /* fx-dosclose round 3: the file system unmounted; its lost metadata
         * images are no longer the session's view (the next mount reads the
         * disk and the hard-error bit sends it to ScanDisk). */
        if (s->resident) {
            unsigned work=0; struct cache_scan scan={0};
            for (struct cache_block *b;(b=scan_next(c,&scan));) {
                scan_service(&work);
                if (b->dev==d && b->lost) lost_release(c,b);
            }
            s->resident=0;
        }
    }
    fs_lock_drop(&c->lock); return e;
}
int cache_fault_state(struct block_cache *c, struct blkdev *d, struct cache_fault_state *out) {
    if (!c || !d || !out) return -FS_EINVAL;
    memset(out,0,sizeof(*out));
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    struct cache_device *s=device(c,d); int e=s ? 0 : -FS_ENOSPC;
    if (s) *out=(struct cache_fault_state){.faults=s->faults,.lost=s->lost,.resident=s->resident,.fault=s->fault,
        .recoverable=s->recoverable,.marked=s->marked,.retrying=s->retry_wait || (s->attempts && !s->error),
        .overflow=s->overflow};
    fs_lock_drop(&c->lock); return e;
}
uint32_t cache_dirty_bytes(struct block_cache *c, struct blkdev *d) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    uint32_t bytes=0;
    for (unsigned i=0;i<CACHE_DEVICES;i++) if (c->devices[i].dev==d) bytes=c->devices[i].dirty_bytes;
    fs_lock_drop(&c->lock); return bytes;
}
void cache_invalidate(struct block_cache *c, struct blkdev *d, bool forget) {
    (void)fs_lock_retake(&c->lock,VFS_WAIT_CACHE);
    /* Every descriptor through the stable cursor: clean() moves a dirty slot
     * to the clean LRU (fx-w32write), which a list cursor would follow. */
    unsigned work=0; struct cache_scan scan={0};
    for (struct cache_block *b;(b=scan_next(c,&scan));) {
        scan_service(&work);
        if (b->dev!=d) continue;
        if (b->busy || b->pins) {
            /* Old I/O can finish after a replacement epoch is attached. Keep
             * its images charged globally, but detach their per-device debt now. */
            if (b->phased && !b->invalid) {
                struct cache_device *s=device(c,d);
                uint32_t held=(CACHE_HINT-1)*512u;
                s->phase_bytes=s->phase_bytes>held ? s->phase_bytes-held : 0;
            }
            if (b->dirty && !b->invalid) { c->dirty_bytes-=b->sector_size; device(c,d)->dirty_bytes-=b->sector_size; }
            if (b->pins && !b->dirty && !b->invalid) {
                c->reserved_bytes-=b->sector_size; device(c,d)->reserved_bytes-=b->sector_size;
            }
            b->invalid=true;
            if (!b->busy) { phase_release(c,b); unhash(c,b); }
        } else { clean(c,b); unhash(c,b); }
    }
    fs_event_wake(&c->changed);
    for (unsigned i=0;i<CACHE_DEVICES;i++) if (c->devices[i].dev==d) {
        c->reserved_bytes-=c->devices[i].reserved_bytes; c->devices[i].reserved_bytes=0;
        if (c->device_epoch==UINT32_MAX) fs_panic("cache epoch exhausted");
        c->devices[i].epoch=++c->device_epoch; c->devices[i].barrier_active=false; c->devices[i].barrier_owner=0;
        if (forget) memset(&c->devices[i],0,sizeof(c->devices[i]));
    }
    fs_lock_drop(&c->lock);
}
int cache_workspace_begin(struct block_cache *c, uint32_t bytes) {
    if (bytes>c->workspace_pages*4096u) return -FS_ENOMEM;
    fs_lock_take(&c->workspace_lock);
    if (c->workspace_in_use) { fs_lock_drop(&c->workspace_lock); return -FS_EBUSY; }
    c->workspace_in_use=true;
    fs_lock_drop(&c->workspace_lock);
    for (unsigned i=0;i<(bytes+4095)/4096;i++) { memset(c->workspace[i],0,4096); fs_service(); }
    return 0;
}
uint8_t *cache_workspace_byte(struct block_cache *c, uint32_t off) {
    if (off>=c->workspace_pages*4096u) fs_panic("workspace bounds");
    return (uint8_t *)c->workspace[off/4096]+off%4096;
}
void cache_workspace_end(struct block_cache *c) {
    fs_lock_take(&c->workspace_lock); c->workspace_in_use=false; fs_lock_drop(&c->workspace_lock);
}
