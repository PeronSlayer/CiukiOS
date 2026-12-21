/* On-disk rules researched in fatgen103; see tests/host/fs/VALIDATION.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include "native_layout.h"
#include <ciuki/system_settings.h>
#include <ciuki/hardware_check.h>
#include <ciuki/blackbox.h>
#include <ciuki/bootlog.h>
#pragma weak blackbox_checkpoint
#include "../include/ciuki/fat_native.h"
bool fat_native_ready(void) { return true; }
#define FAT_TX_CLUSTERS FAT_TRANSACTION_CLUSTERS
#define FAT_JOURNAL_CLUSTERS (4096u/sizeof(uint32_t))
/* f1-89 Amendment 1 item 3: a transaction is built from ordinary 4 KiB
 * pages, never from contiguous frames. Every transaction has the head page
 * below; a mutation adds an entries page, two image pages (16 sectors),
 * their two base and two snapshot pages and a cluster-claim page (nine
 * pages in all); a lookup adds read-copy pages only as it reads. */
struct fat_tx_meta { struct fat_entry original, visible, replacement, unlink_entry; struct fat_cursor cursor;
    uint32_t *capacity_claim; uint32_t claim_pending, claim_credit; };
struct fat_transaction {
    struct fat_transaction *next;
    struct fat_tx_reserve *reserve;
    struct fat_volume *source, view;
    struct fat_transaction_guard guard;
    struct fat_entry entry;
    struct fat_entry *target;
    struct fat_entry *replacement_target;
    struct fat_tx_meta *meta;
    uint8_t *image_pages[FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS];
    /* Shared (non-fill) images keep the bytes they were built from (base)
     * and receive the pinned bytes at reservation (snap): a data
     * transaction that waited without the turn merges its own nibbles onto
     * what others published meanwhile (f1-89 Amendment 1 item 4). */
    uint8_t *base_pages[FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS];
    uint8_t *snap_pages[FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS];
    uint16_t based;
    uint8_t *read_pages[FAT_TX_READ_PAGES];
    uint32_t *clusters;
    uint64_t sequence, dependency, durable_group;
    uint32_t generation, count, allocated;
    unsigned cluster_limit;
    void (*read_data)(void *,uint32_t,void *,unsigned);
    void *read_data_ctx;
    uint64_t sectors[FAT_TX_SECTORS];
    int error;
    bool read_only, visible_pending;
    bool target_initialized;
    void (*on_visible)(void *,const struct fat_entry *);
    void *visible_ctx;
    void (*on_unlinked)(void *,bool);
    enum fat_transaction_op op;
    bool unlink_pending, unlink_replacement, unlink_notified, rename_notified;
    /* Read-only lookups: every sector they read, with the bytes they saw
     * (copies live in images/snapshots, unused by read-only work). A
     * repeated read sees the same copy. Retirement compares these bytes
     * with the cache under the guard: unrelated publications (file data,
     * other directories, other FAT entries) do not restart a reader. */
    uint32_t read_count;
    bool read_overflow;
    /* LOG_WRITE: DATA into owned reserved clusters only (see transaction
     * run). Independent of every other publication's metadata. */
    bool data_only, buffered, strict_durability;
    uint64_t read_sectors[FAT_TX_READ_PAGES*FAT_TX_PAGE_SECTORS];
    /* f1-89 Amendment 1 item 1: a C2 group larger than the 16-sector step
     * is published in chunks that share one cache group (open_group) and
     * are made durable once, by the group's real barrier. fill marks data
     * sectors (new or exclusively owned) that need no read before reserve. */
    uint64_t open_group, last_published;
    bool undurable;
    uint16_t fill;
    /* fx-dosclose round 3: sectors holding metadata (fat_metadata_sector):
     * kept resident by the cache if their write is given up. */
    uint16_t metadata;
    /* f1-89 Amendment 1 item 4: a data operation (its own chain and entry,
     * claimed clusters) gives the writer turn up while it waits for device
     * I/O and rebases on resume. free_synced: the view's free count at the
     * last exchange with the volume; publication adds only the difference. */
    bool suspendable;
    uint32_t free_synced, nosuspend;
    /* fx-fatscan: the volume's free-cluster hint at the last exchange. */
    uint32_t hint_synced;
};
_Static_assert(sizeof(struct fat_transaction)<=4096, "transaction head is one page");
_Static_assert(sizeof(struct fat_tx_meta)<=4096, "transaction entries page");
_Static_assert(FAT_TX_CLUSTERS*sizeof(uint32_t)<=4096, "cluster claims page");
static uint8_t *tx_image(struct fat_transaction *t, unsigned i) {
    return t->image_pages[i/FAT_TX_PAGE_SECTORS]+(size_t)(i%FAT_TX_PAGE_SECTORS)*512;
}
static uint8_t *tx_base(struct fat_transaction *t, unsigned i) {
    return t->base_pages[i/FAT_TX_PAGE_SECTORS]+(size_t)(i%FAT_TX_PAGE_SECTORS)*512;
}
static uint8_t *tx_snap(struct fat_transaction *t, unsigned i) {
    return t->snap_pages[i/FAT_TX_PAGE_SECTORS]+(size_t)(i%FAT_TX_PAGE_SECTORS)*512;
}
static uint8_t *read_copy(struct fat_transaction *t, unsigned i) {
    return t->read_pages[i/FAT_TX_PAGE_SECTORS]+(size_t)(i%FAT_TX_PAGE_SECTORS)*512;
}
/* The pagefile manager cannot reclaim RAM by paging out until its FAT
 * transaction succeeds. Keep the borrowed pages in the suffix so mixed
 * allocations return precisely the frames the caller already owns. */
static void *transaction_page(struct fat_tx_reserve *r) {
    void *p=fs_page_alloc();
    if (!p && r && r->count) {
        p=r->page[--r->count];
        memset(p,0,4096);
    }
    return p;
}
static void transaction_page_free(struct fat_tx_reserve *r, void *p) {
    if (!p) return;
    if (r) for (unsigned i=r->count;i<FAT_TX_RESERVE_PAGES;i++) {
        if (r->page[i]!=p) continue;
        r->page[i]=r->page[r->count];
        r->page[r->count++]=p;
        return;
    }
    fs_page_free(p);
}
static void transaction_free(struct fat_transaction *t) {
    if (!t) return;
    struct fat_tx_reserve *r=t->reserve;
    transaction_page_free(r,t->meta); transaction_page_free(r,t->clusters);
    for (unsigned i=0;i<FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS;i++) {
        transaction_page_free(r,t->image_pages[i]);
        transaction_page_free(r,t->base_pages[i]);
        transaction_page_free(r,t->snap_pages[i]);
    }
    for (unsigned i=0;i<FAT_TX_READ_PAGES;i++) transaction_page_free(r,t->read_pages[i]);
    transaction_page_free(r,t);
}
static struct fat_transaction *transaction_alloc(bool mutation, struct fat_tx_reserve *r) {
    struct fat_transaction *t=transaction_page(r);
    if (!t) return 0;
    t->reserve=r;
    if (!mutation) return t;
    t->meta=transaction_page(r); t->clusters=transaction_page(r);
    for (unsigned i=0;i<FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS;i++) {
        t->image_pages[i]=transaction_page(r);
        t->base_pages[i]=transaction_page(r);
        t->snap_pages[i]=transaction_page(r);
    }
    bool complete=t->meta && t->clusters;
    for (unsigned i=0;i<FAT_TX_SECTORS/FAT_TX_PAGE_SECTORS;i++)
        complete&=t->image_pages[i] && t->base_pages[i] && t->snap_pages[i];
    if (!complete) { transaction_free(t); return 0; }
    return t;
}
static int transaction_publish(struct fat_volume *, bool durable);
static int transaction_durable(struct fat_volume *);
static void defrag_redo_forget(struct fat_volume *);
static uint8_t *defrag_redo_image(struct fat_volume *v,unsigned i) {
    return i<8 ? v->defrag_redo+i*512u : v->defrag_redo_more+(i-8)*512u;
}
static int rename_publish(struct fat_volume *,struct fat_entry *,struct fat_entry *,struct fat_entry *,
                          const uint16_t *,unsigned,const uint8_t [11]);
static int defrag_compact_recover(struct fat_volume *,bool);
/* Deferred mounts must discover a namespace redo before exposing names,
 * including read-only browsing. A failed discovery remains a read gate. */
static int defrag_namespace_ready(struct fat_volume *v) {
    if (!v->defrag_find) return 0;
    int e=defrag_compact_recover(v,false);
    if (e) {
        v->defrag_find=true; v->defrag_find_cluster=v->root;
        v->defrag_find_sector=v->defrag_find_clusters=0;
    } else v->defrag_find=false; /* overlay is ready before readers pass */
    return e;
}
static bool transaction_suspend(struct fat_transaction *);
static void transaction_resume(struct fat_transaction *);
static int transaction_enter(struct fat_transaction *t) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD); /* fx-q3io */
    int e=t->guard.enter(t->guard.ctx);
    cost_switch(cost,phase);
    if (e) return e;
    if ((!t->data_only && t->source->mutation_sequence!=t->sequence) ||
        t->source->dev->media_generation!=t->generation || !t->source->mounted || t->source->dev->quarantined) e=-FS_EAGAIN;
    if (!e && t->source->readonly && !t->read_only) e=-FS_EROFS;
    if (e) t->guard.leave(t->guard.ctx);
    return e;
}
static int transaction_enter_wait(struct fat_transaction *t) {
    int e;
    while ((e=transaction_enter(t))==-FS_EBUSY) {
        if ((e=fs_request_check())) break;
        if (t->guard.wait) { if ((e=t->guard.wait(t->guard.ctx))) break; }
        else fs_service();
    }
    return e;
}
/* The transaction list and in-flight sets are only walked or changed under
 * the namespace turn (claim, publication guard or retirement) or by a legacy
 * caller retaining the old mutation guard, which claim excludes. */
static bool cluster_reserved(struct fat_volume *v, uint32_t c) {
    struct fat_transaction *self=v->transaction;
    struct fat_volume *source=self ? self->source : v;
    for (struct fat_transaction *t=source->transactions;t;t=t->next)
        if (t!=self) for (unsigned i=0;i<t->allocated;i++) if (t->clusters[i]==c) return true;
    return false;
}
static int transaction_claim(struct fat_transaction *t) {
    if (!t->guard.claim) return transaction_enter_wait(t);
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD); /* fx-q3io */
    int e;
    while ((e=t->guard.claim(t->guard.ctx))==-FS_EBUSY) {
        if ((e=fs_request_check())) break;
        if (t->guard.wait) { if ((e=t->guard.wait(t->guard.ctx))) break; }
        else fs_service();
    }
    cost_switch(cost,phase);
    return e;
}
static void transaction_unclaim(struct fat_transaction *t) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD); /* fx-q3io */
    if (t->guard.claim) t->guard.unclaim(t->guard.ctx); else t->guard.leave(t->guard.ctx);
    cost_switch(cost,phase);
}
static int transaction_cluster(struct fat_volume *v, uint32_t c) {
    struct fat_transaction *t=v->transaction;
    if (!t) return cluster_reserved(v,c) ? -FS_EBUSY : 0;
    int e=transaction_claim(t); if (e) return e;
    if (cluster_reserved(v,c)) e=-FS_EBUSY;
    else {
        unsigned i=0; while (i<t->allocated && t->clusters[i]!=c) i++;
        if (i==t->allocated) {
            if (i==t->cluster_limit) e=-FS_ENOSPC;
            else if (t->meta->capacity_claim && *t->meta->capacity_claim) {
                --*t->meta->capacity_claim; t->meta->claim_credit++; t->meta->claim_pending++;
                t->clusters[t->allocated++]=c;
            } else if (t->source->free_clusters<=t->source->capacity_reserved) e=-FS_ENOSPC;
            else {
                t->source->capacity_reserved++; t->meta->claim_pending++;
                t->clusters[t->allocated++]=c;
            }
        }
    }
    transaction_unclaim(t); return e;
}
static uint32_t mask(struct fat_volume *v) { return v->type==12 ? 0xfff : v->type==16 ? 0xffff : 0xfffffff; }
static uint32_t cleanbit(struct fat_volume *v) { return v->type==16 ? 0x8000 : v->type==32 ? 0x8000000 : 0; }
static uint32_t errorbit(struct fat_volume *v) { return cleanbit(v)>>1; }
static bool valid(struct fat_volume *v, uint32_t c) { return c>=2 && c<v->clusters+2; }
static bool eoc(struct fat_volume *v, uint32_t c) { return c>=(mask(v)-7); }
/* fx-fatscan: next_free is the FAT32 FSInfo FSI_Nxt_Free hint ("where to
 * start looking for free clusters", typically just past the last cluster
 * allocated). It advances past each allocation, wraps once at the end and is
 * never lowered by a release (Linux fat prev_free). Of two hints, the one
 * further along from a common start, cyclically, has seen more allocation. */
static uint32_t hint_distance(struct fat_volume *v, uint32_t from, uint32_t c) {
    return c>=from ? c-from : c+v->clusters-from;
}
static uint32_t hint_further(struct fat_volume *v, uint32_t from, uint32_t a, uint32_t b) {
    if (!valid(v,b)) return valid(v,a) ? a : 2;
    if (!valid(v,from) || !valid(v,a)) return b;
    return hint_distance(v,from,b)>hint_distance(v,from,a) ? b : a;
}
static void hint_advance(struct fat_volume *v, uint32_t from, uint32_t next) {
    v->next_free=hint_further(v,from,v->next_free,valid(v,next) ? next : 2);
}
extern void klog(const char *, ...) __attribute__((weak));
static void context(struct fat_volume *v, const char *file) {
    unsigned i=0;
    if (file) for (;i+1<sizeof(v->operation_file) && file[i];i++)
        v->operation_file[i]=(uint8_t)file[i]<=32 ? '_' : file[i];
    v->operation_file[i]=0;
}
const char *fat_readonly_reason(const struct fat_volume *v) {
    if (v->readonly_reason) return v->readonly_reason;
    uint32_t r=v->ro_reasons;
    return r&FAT_RO_CORRUPT ? "backup_bpb" : r&FAT_RO_COPIES ? "fat_copies" :
        r&FAT_RO_DMF ? "dmf_read_only" : r&FAT_RO_WRITE_PROTECTED ? "write_protected" :
        r&FAT_RO_IO_FLAG ? "io_flag" : r&FAT_RO_LOST ? "lost_clusters" :
        r&FAT_RO_WRITE_ERROR ? "write_error" : r&FAT_RO_ACTIVE_ONLY ? "active_fat_only" :
        r&FAT_RO_DURABILITY ? "durability" : r&FAT_RO_DIRTY ? "dirty" : "requested";
}
void fat_revoke_write(struct fat_volume *v, const char *reason, uint32_t cluster) {
    v->readonly=true;
    if (v->readonly_reason) return;
    v->readonly_reason=reason;
    memcpy(v->readonly_file,v->operation_file,sizeof(v->readonly_file));
    v->readonly_cluster=cluster;
    v->diagnostic=reason;
    if (klog) klog("[storage] readonly reason=%s file=%s cluster=%u",
        reason,v->readonly_file[0] ? v->readonly_file : "volume",cluster);
    if (blackbox_checkpoint) blackbox_checkpoint();
}
/* fx-fatchain: a view revokes writes and logs the record when the fault is
 * seen, naming the file it was working on. Its owner adopts that record:
 * before, fat_revoke_write(owner,...) logged a second record naming the
 * owner's own operation file (trial boot 193: "file=SAVE", a directory the
 * game had created earlier, after "file=c0a0b.HL1" for the same lost link),
 * and storage_readonly_info reported that wrong file. */
void fat_revoke_adopt(struct fat_volume *v, const struct fat_volume *view) {
    v->readonly=true;
    if (v->readonly_reason) return;
    if (!view->readonly_reason) { fat_revoke_write(v,fat_readonly_reason(view),view->readonly_cluster); return; }
    v->readonly_reason=view->readonly_reason;
    memcpy(v->readonly_file,view->readonly_file,sizeof(v->readonly_file));
    v->readonly_cluster=view->readonly_cluster;
    v->diagnostic=view->readonly_reason;
}
static int corrupt(struct fat_volume *v, const char *reason, uint32_t cluster) {
    v->ro_reasons|=FAT_RO_CORRUPT;
    fat_revoke_write(v,reason,cluster);
    return -FS_EUCLEAN;
}
struct fat_prepare_cache {
    uint64_t start[3];
    unsigned count[3];
    uint8_t data[3][BLKDEV_READ_BYTES];
};
static uint32_t used_fat_sectors(struct fat_volume *v)
{ return (uint32_t)(((uint64_t)(v->clusters+2)*v->type+4095)/4096); }
static struct fat_prepare_cache *alloc_windows(struct fat_volume *v) {
    struct fat_prepare_cache *p=fs_contig_alloc(sizeof(*p));
    if (!p) {
        v->diagnostic="FAT read windows unavailable";
        if (klog) klog("[storage] mount_memory kind=windows needed_bytes=%u available_bytes=0 error=%d",
            (unsigned)((sizeof(*p)+4095)&~4095u),-FS_ENOMEM);
    }
    return p;
}
static int window_sector(struct fat_volume *v, uint64_t s, const uint8_t **out)
{
    for(unsigned i=0;i<v->defrag_redo_count;i++)if(v->defrag_redo_sector[i]==s) {
        *out=defrag_redo_image(v,i);return 0;
    }
    struct fat_prepare_cache *p=v->prepare_cache;
    unsigned slot=2, count=1;
    uint64_t base=s;
    if (v->type && s>=v->reserved && s<v->reserved+(uint64_t)v->fats*v->fat_sectors) {
        slot=(unsigned)((s-v->reserved)/v->fat_sectors);
        uint64_t first=v->reserved+(uint64_t)slot*v->fat_sectors;
        uint64_t end=first+used_fat_sectors(v);
        if (s<end) {
            base=first+((s-first)/BLKDEV_READ_SECTORS)*BLKDEV_READ_SECTORS;
            count=(unsigned)(end-base);
            if (count>BLKDEV_READ_SECTORS) count=BLKDEV_READ_SECTORS;
        }
    }
    if (s<p->start[slot] || s-p->start[slot]>=p->count[slot]) {
        p->count[slot]=0;
        if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
        if (file_read_cancelled && file_read_cancelled()) return -4;
        int e=(v->preparing || v->dev->logical) ? blkdev_read(v->dev,v->start+base,count,p->data[slot]) :
            cache_read_run(v->cache,v->dev,v->start+base,count,p->data[slot]);
        if (e) return e;
        p->start[slot]=base; p->count[slot]=count;
    }
    *out=p->data[slot]+(size_t)(s-p->start[slot])*512;
    return 0;
}
/* f1-93: a logical provider's device call. The attaching VFS may give the
 * caller's volume guard up around it (fat_volume.io_window); the frontier is
 * taken before, under the guard. Unpublished mounts and views call directly. */
struct device_call { struct blkdev *dev; enum blk_operation op; uint64_t lba, frontier; uint32_t count; void *data; };
static int device_call(void *arg) {
    struct device_call *c=arg;
    return c->op==BLK_READ ? blkdev_read(c->dev,c->lba,c->count,c->data) :
        blkdev_request(c->dev,c->op,c->lba,c->count,c->data,BLK_BACKGROUND,c->frontier);
}
static int logical_device(struct fat_volume *v, enum blk_operation op, uint64_t lba, uint32_t count, void *data) {
    struct device_call c={v->dev,op,lba,v->publication_frontier,count,data};
    if (v->io_window && !v->preparing && !v->transaction) return v->io_window(v->io_window_ctx,v,op==BLK_WRITE,device_call,&c);
    return device_call(&c);
}
/* readsec's read-ahead: to the end of the FAT copy, cluster or root
 * directory, at most one 64 KiB run. */
static unsigned readahead_count(const struct fat_volume *v, uint64_t s) {
    uint64_t end=s+1;
    if (v->type && v->fat_sectors && s>=v->reserved && s<v->reserved+(uint64_t)v->fats*v->fat_sectors)
        end=v->reserved+((s-v->reserved)/v->fat_sectors+1)*v->fat_sectors;
    else if (v->spc && s>=v->data_sector)
        end=s+v->spc-(s-v->data_sector)%v->spc;
    else if (v->root_entries && s>=v->root_sector && s<v->data_sector)
        end=v->data_sector;
    if (end>v->sectors) end=v->sectors;
    return (unsigned)(end-s>BLKDEV_READ_SECTORS ? BLKDEV_READ_SECTORS : end-s);
}
static int readsec_device(struct fat_volume *, uint64_t, void *, bool);
static int readsec_mode(struct fat_volume *v, uint64_t s, void *b, bool single) {
    int interrupted=fs_request_check(); if (interrupted) return interrupted;
    for(unsigned i=0;i<v->defrag_redo_count;i++)if(v->defrag_redo_sector[i]==s) {
        memcpy(b,defrag_redo_image(v,i),512);return 0;
    }
    struct fat_transaction *t=v->transaction;
    if (t && t->read_only) {
        for (unsigned i=0;i<t->read_count;i++)
            if (t->read_sectors[i]==s) { memcpy(b,read_copy(t,i),512); return 0; }
        int e=readsec_device(v,s,b,single);
        if (!e) {
            unsigned page=t->read_count/FAT_TX_PAGE_SECTORS;
            if (t->read_count<FAT_TX_READ_PAGES*FAT_TX_PAGE_SECTORS && !t->read_pages[page])
                t->read_pages[page]=transaction_page(t->reserve);
            if (t->read_count<FAT_TX_READ_PAGES*FAT_TX_PAGE_SECTORS && t->read_pages[page]) {
                t->read_sectors[t->read_count]=s; memcpy(read_copy(t,t->read_count++),b,512);
            } else t->read_overflow=true; /* validated by the sequence only */
        }
        return e;
    }
    if (t) for (unsigned i=0;i<t->count;i++)
        if (t->sectors[i]==s) { memcpy(b,tx_image(t,i),512); return 0; }
    /* A cold read gives the writer turn up (item 4) when every buffered
     * image is owned data (fill): no shared sector image can go stale. */
    if (t && t->suspendable && !t->nosuspend && t->fill==(uint16_t)((1u<<t->count)-1u) &&
        cache_peek(v->cache,v->dev,v->start+s,b) && transaction_suspend(t)) {
        /* The read made without the turn only warms the cache: another
         * writer may publish this sector before we resume, so the bytes we
         * use are read again under the turn (normally a cache hit). */
        int e=readsec_device(v,s,b,single);
        transaction_resume(t);
        if (!e) e=t->error;
        if (!e) e=readsec_device(v,s,b,single);
        return e;
    }
    return readsec_device(v,s,b,single);
}
static int readsec(struct fat_volume *v, uint64_t s, void *b) {
    return readsec_mode(v,s,b,false);
}
/* fx-dosvm-beta1: a logical provider has no block cache in front of FAT,
 * so a chain walk made one provider call per entry: Shadow Warrior's 4-byte
 * read deep into SW.GRP (26 MB, 2 KiB clusters) walked 12,144 links, held
 * the private C: for 2 s and ended in INT 24h (f6cf25f5, 71d79b43). Keep
 * the last FAT sectors read in the device's window, so a walk costs one
 * provider read per FAT sector of entries. Each slot is a sequence-counted
 * snapshot (a seqlock): a reader racing a refill misses and reads the
 * provider. Directory and data sectors keep their direct path. */
static bool lwin_sector(const struct fat_volume *v, uint64_t s) {
    return s>=v->reserved && s<v->reserved+(uint64_t)v->fats*v->fat_sectors;
}
static bool lwin_get(struct blkdev_fat_window *w, uint64_t lba, uint32_t seq, uint32_t generation, void *b) {
    for (unsigned i=0;i<BLKDEV_FAT_WINDOW;i++) {
        struct blkdev_fat_slot *slot=&w->slot[i];
        uint32_t before=__atomic_load_n(&slot->version,__ATOMIC_ACQUIRE);
        if ((before&1) || !slot->valid || slot->lba!=lba || slot->seq!=seq || slot->generation!=generation) continue;
        memcpy(b,slot->data,512);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&slot->version,__ATOMIC_RELAXED)==before) {
            __atomic_add_fetch(&w->hits,1,__ATOMIC_RELAXED); return true;
        }
    }
    return false;
}
static void lwin_put(struct blkdev_fat_window *w, uint64_t lba, uint32_t seq, uint32_t generation, const void *b) {
    struct blkdev_fat_slot *slot=&w->slot[__atomic_fetch_add(&w->next,1,__ATOMIC_RELAXED)%BLKDEV_FAT_WINDOW];
    uint32_t before=__atomic_load_n(&slot->version,__ATOMIC_RELAXED);
    if ((before&1) || !__atomic_compare_exchange_n(&slot->version,&before,before+1,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))
        return;
    slot->lba=lba; slot->seq=seq; slot->generation=generation; slot->valid=true; memcpy(slot->data,b,512);
    __atomic_store_n(&slot->version,before+2,__ATOMIC_RELEASE);
}
static int logical_fat_read(struct fat_volume *v, uint64_t s, void *b) {
    struct blkdev_fat_window *w=__atomic_load_n(&v->dev->fat_window,__ATOMIC_ACQUIRE);
    if (!w || !lwin_sector(v,s)) return logical_device(v,BLK_READ,v->start+s,1,b);
    uint32_t seq=__atomic_load_n(&v->dev->fat_seq,__ATOMIC_ACQUIRE), generation=v->dev->media_generation;
    if (lwin_get(w,v->start+s,seq,generation,b)) return 0;
    __atomic_add_fetch(&w->reads,1,__ATOMIC_RELAXED);
    int e=logical_device(v,BLK_READ,v->start+s,1,b);
    if (!e) lwin_put(w,v->start+s,seq,generation,b);
    return e;
}
static int readsec_device(struct fat_volume *v, uint64_t s, void *b, bool single) {
    if (v->cache_only) {
        if (s>=v->sectors) return corrupt(v,"sector_bounds",0);
        if (!cache_peek(v->cache,v->dev,v->start+s,b)) return 0;
        if (v->cache_miss==UINT64_MAX) v->cache_miss=s;
        return -FS_EAGAIN;
    }
    /* Four 64 KiB cached runs * 128 us bulk <=512 us. Batching also
     * keeps a 1 us cached FAT decode below 10% checkpoint overhead. */
    static unsigned work;
    if (!(__atomic_add_fetch(&work,1,__ATOMIC_RELAXED) & 3u)) fs_service();
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
    if (file_read_cancelled && file_read_cancelled()) return -4; /* EINTR, before issuance */
    if (s>=v->sectors) return corrupt(v,"sector_bounds",0);
    int e;
    if (v->prepare_cache) {
        const uint8_t *p;
        e=window_sector(v,s,&p); if (!e) memcpy(b,p,512);
    } else if (v->preparing) e=blkdev_read(v->dev,v->start+s,1,b);
    else if (v->dev->logical) e=logical_fat_read(v,s,b);
    else if (v->mount_pending || v->bounded_io) e=cache_read(v->cache,v->dev,v->start+s,b);
    else e=cache_read_ahead(v->cache,v->dev,v->start+s,single ? 1 : readahead_count(v,s),b);
    if (e && (e==-FS_EQUARANTINED || v->dev->quarantined)) {
        v->ro_reasons|=FAT_RO_WRITE_ERROR;
        fat_revoke_write(v,"device_quarantined",0);
    }
    return e ? (e==-FS_EQUARANTINED ? -FS_EIO : e) : 0;
}
static int write_error(struct fat_volume *v, int e) {
    if (fs_error_device(e)) {
        v->ro_reasons|=FAT_RO_WRITE_ERROR;
        if (e==-FS_EROFS) v->ro_reasons|=FAT_RO_WRITE_PROTECTED;
        fat_revoke_write(v,e==-FS_EROFS ? "write_protected" : "write_error",0);
        const struct vfs_request *r=fs_request_current();
        if (r && r->cleanup_status && !*r->cleanup_status) *r->cleanup_status=e;
    }
    return e;
}
/* fx-dosclose round 2 (Windows 98 model, docs/design/fat-metadata-write-
 * behind.md "Write faults after round 2"): the result of a durability
 * request whose captured frontier the cache finished with failed sectors
 * abandoned after recording the hard error (completion.recorded). The
 * requester gets the error; the volume stays writable, as Windows 98 keeps
 * working after a disk write error and runs ScanDisk with Surface Scan at
 * the next start (Resource Kit ch. 10, wrkc10_1.htm). Any other device
 * error keeps write_error's revocation. */
static int barrier_result(struct fat_volume *v, int e) {
    if (!e || !fs_error_device(e) || !v->completion.recorded || v->completion.error!=e) return write_error(v,e);
    const struct vfs_request *r=fs_request_current();
    if (r && r->cleanup_status && !*r->cleanup_status) *r->cleanup_status=e;
    return e;
}
static int logical_admit(struct fat_volume *,unsigned);
static int logical_hold(struct fat_volume *,unsigned *,unsigned);
static void logical_retire(struct fat_volume *,unsigned *,unsigned);
static int finish_delete(struct fat_volume *);
static int finish_mirrors(struct fat_volume *v);
static int quiet_redirty(struct fat_volume *v);
static int writable(struct fat_volume *v) {
    if (v->layout_recovery || v->layout_probe_pending) return -FS_EUCLEAN;
    int e=v->dev->logical ? 0 : cache_error(v->cache,v->dev); if (e) return write_error(v,e);
    if (!v->mounted || v->readonly) return -FS_EROFS;
    if (!v->dev->write) return write_error(v,-FS_EROFS);
    if (!blkdev_durable(v->dev)) return write_error(v,-FS_EIO);
    if ((e=quiet_redirty(v))) return e; /* fx-usbstick round 2: in use again before any change */
    e=finish_mirrors(v); return e ? e : finish_delete(v);
}
static int barrier(struct fat_volume *v);
static bool lazy_allowed(const struct fat_volume *v) {
    const struct system_perf *p=system_performance ? system_performance() : 0;
    return !v->dev->logical && !v->preparing && (!p || !p->disable_write_behind) &&
        (!v->removable_trusted || (p && p->removable_write_behind));
}
static enum cache_ordered_stage write_stage(const struct fat_volume *v) {
    return v->publication_stage==FAT_P_NAMES ? CACHE_NAMES :
        v->publication_stage==FAT_P_PREPARE ? CACHE_PREPARED : v->publication_stage==FAT_P_DELETE ? CACHE_RETIRE :
        v->publication_stage==FAT_P_RECLAIM ? CACHE_RECLAIM : v->publication_stage==FAT_P_FSINFO ? CACHE_HINT :
        v->publication_stage==FAT_P_INIT ? CACHE_INIT : v->publication_stage==FAT_P_DATA ? CACHE_DATA :
        v->publication_stage==FAT_P_CHAIN ? CACHE_CHAIN : v->publication_stage==FAT_P_LINK ? CACHE_LINK : CACHE_DIRECTORY;
}
static int publication_stage(struct fat_volume *v, enum fat_publication_stage stage) {
    if (v->publication_pending && v->publication_stage!=stage) {
        int e=barrier(v); if (e) return e;
    }
    v->publication_stage=stage; return 0;
}
static int publication_begin(struct fat_volume *v) {
    if (v->publication_pending) return 0;
    if (v->publication_count==UINT64_MAX ||
        (v->publication_count && v->publication_generation!=v->dev->media_generation)) return write_error(v,-FS_EIO);
    v->publication_generation=v->dev->media_generation;
    int e=0;
    if (!v->preparing && !v->dev->logical) e=cache_group_begin(v->cache,v->dev,&v->publication_frontier);
    else v->publication_frontier=v->publication_count+1;
    if (e) return write_error(v,e);
    v->publication_group=++v->publication_count; v->publication_pending=true;
    if (v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,'G',0);
    return 0;
}
/* fx-17b: background free count. One byte per active-FAT sector holds the
 * free entries counted in it; a dirty bit per sector says that sector must
 * be (re)counted. Every publication of an active-FAT sector sets its bit
 * after the new bytes are in the cache; a step clears the bit before it
 * reads, so a count is never older than the last publication it saw. */
struct fat_census {
    uint32_t sectors, cursor, started_ms;
    bool integrity, agree, ownership_first;
    uint32_t pending, total;
    uint8_t *runs; /* one bounded contiguous window per FAT copy */
    struct fat_background *background;
    uint8_t *free;     /* entries free per sector, valid once counted */
    uint32_t *dirty;   /* sectors still to count */
};
#define FAT_MOUNT_CENSUS_BYTES (512u*1024u)
static int census_begin(struct fat_volume *);
static void census_mark(struct fat_volume *v, uint64_t s) {
    struct fat_census *c=v->census;
    if (!c) return;
    uint64_t base=v->reserved+(uint64_t)v->active_fat*v->fat_sectors;
    if (s<base || s-base>=c->sectors) return;
    uint32_t i=(uint32_t)(s-base);
    uint32_t bit=1u<<(i%32);
    if (!(__atomic_fetch_or(&c->dirty[i/32],bit,__ATOMIC_ACQ_REL)&bit))
        __atomic_add_fetch(&c->pending,1,__ATOMIC_RELEASE);
}
/* fx-dosclose round 3: a sector the file system reads back as structure:
 * the reserved area, every FAT copy and the fixed root directory (below
 * data_sector), every write of a non-DATA publication stage (directory
 * entries, chains, links, FSInfo, the FAT[1] flags), and the zeroed clusters
 * of a new or grown directory (directory_fill). The cache keeps such a
 * sector's image resident if its write is given up after a write fault
 * (cache.h CACHE_LOST_RESIDENT); file data keeps MS-DOS's lost-buffer rule. */
static bool fat_metadata_sector(const struct fat_volume *v, uint64_t s) {
    return s<v->data_sector || v->publication_stage!=FAT_P_DATA || v->directory_fill;
}
static int writesec(struct fat_volume *v, uint64_t s, const void *b) {
    int interrupted=fs_request_check(); if (interrupted) return write_error(v,interrupted);
    if (v->transaction) {
        struct fat_transaction *t=v->transaction;
        if (t->error) return t->error;
        if (s>=v->sectors) return -FS_EIO;
        unsigned i=0; while (i<t->count && t->sectors[i]!=s) i++;
        unsigned cost=v->write_behind && write_stage(v)!=CACHE_DATA ? CACHE_HINT : 1u;
        unsigned limit=2*v->cache->dirty_budget/(512u*cost);
        if (!limit) return -FS_ENOSPC;
        if (limit>FAT_TX_SECTORS) limit=FAT_TX_SECTORS;
        /* Seven prefix patches per metadata sector still fit the short
         * CPU-only publication turn; transport retains its 64-sector cap. */
        if (cost>1 && limit>4) limit=4;
        bool fill=v->publication_stage==FAT_P_DATA && s>=v->data_sector;
        if (i==limit) {
            /* Not a C2 boundary: publish the chunk, no durability wait.
             * fx-fatchain: never give the writer turn up before a shared
             * (non-fill) image arrives. The caller computed `b` from a read
             * made under the turn; were the turn given up, another writer
             * could publish this sector before the base below is taken, and
             * the merge would read that writer's entries as ours and
             * overwrite them with the stale bytes. Trial boot 193: a 1 MiB
             * pagefile step (metadata write-behind, four sectors per chunk)
             * zeroed live c0a0b.HL1 links in FAT copy 0. Round 2: an owned
             * data (fill) image needs no base and is never merged, so its
             * chunk still gives the turn up while the cache admits it
             * (f1-89 A1 item 4: 133 yields per 1 MiB write, not 6). */
            if (!fill) t->nosuspend++;
            int e=transaction_publish(v,false);
            if (!fill) t->nosuspend--;
            if (e) return e;
            i=0;
        }
        if (i==t->count) {
            t->sectors[t->count++]=s;
            if (fill) t->fill|=(uint16_t)(1u<<i); else t->fill&=(uint16_t)~(1u<<i);
            t->metadata&=(uint16_t)~(1u<<i);
            /* The resident bytes this image was built from: the caller read
             * them under the turn, and we have not published over them. */
            if (!cache_peek(v->cache,v->dev,v->start+s,tx_base(t,i))) t->based|=(uint16_t)(1u<<i);
            else t->based&=(uint16_t)~(1u<<i);
        } else if (!fill) t->fill&=(uint16_t)~(1u<<i);
        if (fat_metadata_sector(v,s)) t->metadata|=(uint16_t)(1u<<i);
        memcpy(tx_image(t,i),b,512); v->publication_pending=true;
        /* The block queue applies its measured-service command cap. At most
         * 8 KiB of cached images are published in one short CPU-only turn. */
        return 0;
    }
    static unsigned work;
    if (!(__atomic_add_fetch(&work,1,__ATOMIC_RELAXED) & 3u)) fs_service();
    if (s>=v->sectors) return corrupt(v,"sector_bounds",0);
    if (v->mutation_sequence==UINT64_MAX) return write_error(v,-FS_EIO);
    int e=publication_begin(v); if (e) return e;
    if (v->prepare_cache) for (unsigned i=0;i<3;i++)
        if (s>=v->prepare_cache->start[i] && s-v->prepare_cache->start[i]<v->prepare_cache->count[i])
            v->prepare_cache->count[i]=0;
    v->write_credit=v->credit;
    e=v->preparing ? blkdev_request(v->dev,BLK_WRITE,v->start+s,1,(void *)b,BLK_BACKGROUND,v->publication_frontier) :
        v->dev->logical ? logical_device(v,BLK_WRITE,v->start+s,1,(void *)b) :
        fat_metadata_sector(v,s) ? cache_write_metadata(v->cache,v->dev,v->start+s,b,v->write_behind ? (unsigned)write_stage(v) : 0u) :
        v->write_behind ? cache_write_ordered(v->cache,v->dev,v->start+s,b,write_stage(v)) :
        cache_write(v->cache,v->dev,v->start+s,b);
    if (v->dev->logical || v->preparing) blkdev_fat_changed(v->dev); /* even a failed write may have landed */
    v->write_credit=0;
    if (!e) { v->mutation_sequence++; census_mark(v,s); }
    if (e && v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,'E',e);
    return write_error(v,e);
}
static int barrier(struct fat_volume *v) {
    int pending=finish_mirrors(v);
    if (pending) { v->completion.error=pending; v->completion.incomplete=true; return pending; }
    if (v->transaction) return transaction_publish(v,!v->write_behind);
    if (v->write_behind) { v->publication_pending=false; return 0; }
    int e=fs_request_check();
    if (e) { v->completion.error=e; v->completion.incomplete=true; }
    else if (!v->preparing && !v->dev->logical) e=cache_barrier_record(v->cache,v->dev,&v->completion);
    else {
        e=!blkdev_durable(v->dev) ? -FS_EROFS :
            v->dev->write_cache_state==BLKDEV_CACHE_DISABLED ? 0 :
            v->preparing ? blkdev_request(v->dev,BLK_FLUSH,0,0,0,BLK_BACKGROUND,v->publication_frontier) :
            logical_device(v,BLK_FLUSH,0,0,0);
        v->completion=(struct cache_completion){.group=v->publication_group,
            .generation=v->dev->media_generation,.error=e,.incomplete=e!=0};
    }
    if (v->publication_pending) {
        /* fx-dosclose round 2: a recorded fault finished the frontier. */
        if (!e || v->completion.recorded) { v->publication_durable=v->publication_count; v->publication_pending=false; }
        if (v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,e ? 'E' : 'B',e);
    }
    return barrier_result(v,e);
}
static void identity_changed(struct fat_volume *v, const struct fat_entry *before,
                             const struct fat_entry *after, enum fat_identity_change why) {
    if (v->transaction) {
        struct fat_transaction *t=v->transaction;
        if (why==FAT_ID_UNLINK && t->unlink_notified) { t->unlink_notified=false; return; }
        if (why==FAT_ID_RENAME && t->rename_notified) { t->rename_notified=false; return; }
        int e=transaction_enter_wait(t);
        if (e) { t->error=e; return; }
        if (t->source->identity_changed) t->source->identity_changed(t->source->identity_ctx,t->source,before,after,why);
        if (why==FAT_ID_UNLINK) {
            bool replacement=before==&t->meta->replacement;
            struct fat_entry *target=replacement ? t->replacement_target : t->target;
            if (target) target->index=UINT32_MAX;
            if (!replacement) t->meta->original.index=UINT32_MAX;
            if (t->on_unlinked) t->on_unlinked(t->visible_ctx,replacement);
        }
        t->guard.leave(t->guard.ctx); return;
    }
    if (v->identity_changed) v->identity_changed(v->identity_ctx,v,before,after,why);
}
static uint32_t offset(struct fat_volume *v, uint32_t c) { return v->type==12 ? c+c/2 : c*(v->type/8); }
static int fat_bytes(struct fat_volume *v, unsigned copy, uint32_t off, uint8_t *p, unsigned n, bool wr) {
    uint8_t b[512];
    /* fx-fatchain round 2: an entry split across two sectors (FAT12 at
     * offset 511) is read in one turn. A cold second sector could otherwise
     * give the turn up after the first byte was copied: the value would mix
     * bytes from before and after another writer's publication, and
     * set_cluster_copies would store the stale neighbour nibble (cluster
     * c-1's high nibble for an odd c) back with its write. */
    struct fat_transaction *held=!wr && off%512+n>512 ? v->transaction : 0;
    if (held) held->nosuspend++;
    int e=0;
    while (n) {
        uint32_t s=v->reserved+copy*v->fat_sectors+off/512;
        FS_WORK(FS_WORK_FAT_READ,v->dev->logical,1);
        unsigned take=512-off%512; if (take>n) take=n;
        /* A write stores bytes computed from an earlier read (a FAT12 pair
         * shares a nibble with its neighbour): no turn suspension between. */
        if (wr && v->transaction) v->transaction->nosuspend++;
        e=readsec(v,s,b);
        if (wr && v->transaction) v->transaction->nosuspend--;
        if (e) break;
        if (wr) { memcpy(b+off%512,p,take); if ((e=writesec(v,s,b))) break; }
        else memcpy(p,b+off%512,take);
        off+=take; p+=take; n-=take;
    }
    if (held) held->nosuspend--;
    return e;
}
/* Decode within resident 64 KiB runs. The census and ownership walk do not
 * copy a sector or acquire the shared cache mutex for each FAT entry. FAT12
 * entries spanning sectors retain the byte decoder. */
static int cache_charge(struct fat_volume *v, unsigned units);
static int get_copy(struct fat_volume *v, unsigned copy, uint32_t c, uint32_t *out) {
    FS_WORK(FS_WORK_FAT_ENTRY,v->dev->logical,1);
    /* Cached entry decode: 128 * 1 us = 128 us. This also covers callers
     * whose outer loops skip allocated clusters or follow fragmented links.
     * The volume reservation retains FAT ordering across fs_service.
     * f1-93b: a cache-only section (the caller holds the volume guard) is
     * bounded by work instead and never reaches a preemption point. */
    static unsigned work;
    if (v->cache_only) { int e=cache_charge(v,2); if (e) return e; }
    else if (!(__atomic_add_fetch(&work,1,__ATOMIC_RELAXED) & 127u)) fs_service();
    uint32_t off=offset(v,c), x;
    if (v->prepare_cache && (v->type!=12 || off%512!=511)) {
        const uint8_t *p;struct fat_prepare_cache *w=v->prepare_cache;
        uint64_t sector=v->reserved+(uint64_t)copy*v->fat_sectors+off/512;
        if (!v->defrag_redo_count && sector>=w->start[copy] && sector-w->start[copy]<w->count[copy])
            p=w->data[copy]+(size_t)(sector-w->start[copy])*512;
        else { int e=window_sector(v,sector,&p);if (e) return e; }
        x=v->type==32 ? fs_rd32(p+off%512) : fs_rd16(p+off%512);
    } else {
        uint8_t b[4]; int e=fat_bytes(v,copy,off,b,v->type==32 ? 4 : 2,false);
        if (e) return e;
        x=v->type==32 ? fs_rd32(b) : fs_rd16(b);
    }
    if (v->type==12 && (c&1)) x>>=4;
    *out=x&mask(v); return 0;
}
int fat_get_cluster(struct fat_volume *v, uint32_t c, uint32_t *out) {
    /* A namespace probe with its budget already spent cannot even
     * attempt this link. Do not report a FAT fetch for that refusal. */
    if (v->cache_only && v->cache_progress && v->cache_work>=FAT_CACHED_BUDGET)
        return cache_charge(v,2);
    fs_read_chain_step(); fs_read_fat_sector(); /* one FAT sector fetch per link */
    if (c>=v->clusters+2) return corrupt(v,"fat_bounds",c);
    return get_copy(v,v->active_fat,c,out);
}
static int set_cluster_copies(struct fat_volume *v, uint32_t c, uint32_t value) {
    uint8_t b[4]; unsigned n=v->type==32 ? 4 : 2;
    for (unsigned f=0;f<v->fats;f++) {
        int e=fat_bytes(v,f,offset(v,c),b,n,false); if (e) return write_error(v,e);
        uint32_t x=n==4 ? fs_rd32(b) : fs_rd16(b);
        if (v->type==12) x=(c&1) ? (x&15)|(value<<4) : (x&0xf000)|value;
        else if (v->type==32) x=(x&0xf0000000)|value; else x=value;
        if (n==4) fs_wr32(b,x); else fs_wr16(b,(uint16_t)x);
        if ((e=fat_bytes(v,f,offset(v,c),b,n,true))) return e;
    }
    return 0;
}
static int finish_mirrors(struct fat_volume *v) {
    if (!v->mirror_pending) return 0;
    if (v->mirror_generation!=v->dev->media_generation) return write_error(v,-FS_EIO);
    /* Re-read each copy under the writer turn: preserve its reserved bits
     * and adjacent FAT12 nibble. Repeating an already written entry is safe.
     * No barrier or later mutation may publish past an unfinished intent. */
    unsigned *saved=v->credit; v->credit=v->mirror_owner;
    int e=set_cluster_copies(v,v->mirror_cluster,v->mirror_value);
    v->credit=saved;
    if (!e) {
        struct fat_shrink *s=v->reclaim_shrink;
        if (s && v->mirror_cluster==s->tail && !v->mirror_value) {
            v->free_clusters++; /* fx-fatscan: the hint is not lowered */
            s->tail=s->next; s->phase=3; v->reclaim_shrink=0;
        }
        s=v->link_shrink;
        if (s && v->mirror_cluster==s->last) { s->phase=7; v->link_shrink=0; }
        /* New records spent credits as they appended. Retire the remaining
         * coalesced copies only once, using the original intent's target. */
        logical_retire(v,v->mirror_owner,v->mirror_credit_left);
        v->mirror_pending=false; v->mirror_owner=0;
        (void)logical_hold(v,&v->mirror_credit,0);
    }
    return e;
}
static int set_cluster(struct fat_volume *v, uint32_t c, uint32_t value) {
    if (!v->dev->logical) return set_cluster_copies(v,c,value);
    int e=finish_mirrors(v); if (e) return e;
    unsigned count=v->fats*(v->type==12 && offset(v,c)%512==511 ? 2u : 1u);
    unsigned *saved=v->credit;
    if (!saved) {
        if ((e=logical_hold(v,&v->mirror_credit,count))) return e;
        v->credit=&v->mirror_credit;
    }
    /* No first copy may publish until the entire pair fits in RAM and its
     * owned disk promise. Repair retains that promise across interruptions. */
    e=logical_admit(v,count);
    v->mirror_owner=v->credit; v->credit=saved;
    if (e) { v->mirror_owner=0; (void)logical_hold(v,&v->mirror_credit,0); return e; }
    v->mirror_credit_left=v->mirror_owner && *v->mirror_owner>count ? *v->mirror_owner-count : 0;
    v->mirror_cluster=c; v->mirror_value=value;
    v->mirror_generation=v->dev->media_generation; v->mirror_pending=true;
    return finish_mirrors(v);
}
/* FAT[1] flags: Microsoft FAT specification section 4.2 (contract f1-26).
 * Complete each copy's sector write and barrier before touching the next.
 * A cut between copies remains detectable by the full-sector mount scan.
 * Preserve the hard-error flag and FAT32's reserved upper nibble. */
static int set_clean_copy_durable(struct fat_volume *v, unsigned f, bool clean) {
    if (!cleanbit(v)) return 0;
    int stage_error=publication_stage(v,FAT_P_FLAGS); if (stage_error) return stage_error;
    /* Control flags are durable before any ordinary cache acceptance. */
    unsigned n=v->type/8;
    uint8_t b[4]; int e=fat_bytes(v,f,offset(v,1),b,n,false);
    if (e) return write_error(v,e);
    uint32_t x=n==4 ? fs_rd32(b) : fs_rd16(b);
    /* fx-dosclose round 2: a hard error recorded in this session survives
     * the clean shutdown: Windows 98 sets the clean bit when it exits
     * properly and runs ScanDisk with Surface Scan for the hard-error bit
     * (Resource Kit ch. 10, wrkc10_6.htm, "Hard Sector Error"). */
    struct cache_fault_state faults={0};
    bool hard=clean && !v->dev->logical && !v->preparing && !cache_fault_state(v->cache,v->dev,&faults) && faults.marked;
    x=clean ? x|cleanbit(v)|(hard ? 0 : errorbit(v)) : x&~cleanbit(v);
    if (hard) x&=~errorbit(v);
    if (n==4) fs_wr32(b,x); else fs_wr16(b,(uint16_t)x);
    if ((e=fat_bytes(v,f,offset(v,1),b,n,true)) || (e=barrier(v))) return e;
    return 0;
}
static int set_clean_copy(struct fat_volume *v, unsigned f, bool clean) {
    bool saved=v->write_behind; v->write_behind=false;
    int e=set_clean_copy_durable(v,f,clean);
    v->write_behind=saved; return e;
}
static int set_clean(struct fat_volume *v, bool clean) {
    for (unsigned f=0;f<v->fats;f++) {
        int e=set_clean_copy(v,f,clean); if (e) return e;
    }
    return 0;
}
/* fx-dosclose round 2: where the cache records a write fault for ScanDisk:
 * FAT[1] HrdErrBitMask in every FAT copy (Microsoft FAT specification;
 * Windows 98 Resource Kit ch. 10 "Hard Sector Error"). FAT12 has no such bit,
 * so a FAT12 volume keeps the sticky error and its revocation. Registered
 * when a physical volume becomes writable on a cache whose owner (the
 * storage service) asks for it; withdrawn at unmount. */
static void fault_mark_register(struct fat_volume *v) {
    if (!v->cache || !v->cache->write_faults || v->dev->logical || v->preparing || !errorbit(v) || !v->fats) return;
    struct cache_fault_mark m={.copies=v->fats<CACHE_FAULT_COPIES ? v->fats : CACHE_FAULT_COPIES,
        .offset=(uint16_t)(offset(v,1)%512),.bytes=(uint8_t)(v->type/8),.clear=errorbit(v)};
    for (unsigned f=0;f<m.copies;f++) m.lba[f]=v->start+v->reserved+(uint64_t)f*v->fat_sectors+offset(v,1)/512;
    (void)cache_fault_mark(v->cache,v->dev,&m);
}
/* fx-usbstick round 2: quick removal of removable media (storage.h
 * STORAGE_QUIET_MS). Microsoft FastFAT, Windows-driver-samples
 * filesys/fastfat: cachesup.c FatSetDirtyBcb marks the volume dirty
 * (FatMarkVolume VolumeDirty) before the first metadata change after
 * verfysup.c FatDeferredCleanVolume marked it clean, and re-arms the clean
 * timer; FAT12 has no such bit. Here a removable writable session (Windows
 * 98 VFAT model, fat_enable_write_removable) whose FAT[1] reads clean was
 * cleaned by fat_removable_quiet_clean: the in-use mark goes back, durable
 * (set_clean's per-copy barriers; inside a transaction, its own durable
 * publication), before this change writes anything. A session keeping an
 * inherited dirty indication (dirty_preserved, FastFAT
 * VCB_STATE_FLAG_MOUNTED_DIRTY) is never cleaned. Data-only transactions
 * change no metadata (FastFAT dirties on metadata pins only). The check is
 * one cached FAT[1] read per change on removable media only. */
static uint32_t flags_entry(struct fat_volume *v, int *error) {
    uint8_t b[4]; unsigned n=v->type/8;
    *error=fat_bytes(v,0,offset(v,1),b,n,false);
    return n==4 ? fs_rd32(b) : fs_rd16(b);
}
static int quiet_redirty(struct fat_volume *v) {
    if (!v->removable_trusted || v->dirty_preserved || !cleanbit(v) || v->dev->logical || v->preparing) return 0;
    if (v->transaction && v->transaction->data_only) return 0;
    int e; uint32_t x=flags_entry(v,&e);
    if (e) return write_error(v,e);
    return x&cleanbit(v) ? set_clean(v,false) : 0;
}
/* The storage writer's FatDeferredCleanVolume, called with the drive's
 * writer turn and reservation held (storage_quiet_service). Everything
 * accepted is made durable first (fat_consistent: the FAT_TX_COMMIT
 * barrier, cache write-back and device flush), then FAT[1] gets its
 * clean-shutdown bit in every copy (set_clean, as fat_unmount's). A
 * transaction or an interrupted mirror/deletion still in flight postpones
 * it (-FS_EAGAIN). Returns 1 when FAT[1] was marked clean, else 0. */
int fat_removable_quiet_clean(struct fat_volume *v) {
    if (!v || !v->mounted || v->readonly || !v->writable_session || !v->removable_trusted || v->dev->logical) return -FS_EINVAL;
    if (v->transaction || v->transactions || v->mirror_pending || v->deletion || v->reclaim_shrink || v->link_shrink) return -FS_EAGAIN;
    int e=fat_consistent(v); if (e) return e;
    if (v->dirty_preserved || !cleanbit(v)) return 0;
    uint32_t x=flags_entry(v,&e);
    if (e) return write_error(v,e);
    if (x&cleanbit(v)) return 0;
    return (e=set_clean(v,true)) ? e : 1;
}
static uint32_t cluster_sector(struct fat_volume *v, uint32_t c) { return v->data_sector+(c-2)*v->spc; }
/* fx-q3io: a chain walk decodes every link that lies in the FAT sector it
 * already holds, as fat_chain_clusters() does, instead of one cache lookup,
 * shared-cache lock pair and 512-byte copy per link (fat_get_cluster). A
 * contiguous 46 MB file (11,413 links) costs about 90 sector lookups instead
 * of 11,413. The held copy never outlives a preemption point (one every
 * 512 decodes of a walk), so a walk observes the FAT exactly as per-link
 * reads in the same non-preemptible stretch would. FAT12 entries
 * that straddle two sectors and cache-only sections keep fat_get_cluster. */
struct fat_link_reader { uint64_t loaded; uint32_t decodes; bool stream; uint8_t b[512]; };
static int link_next(struct fat_volume *v, struct fat_link_reader *r, uint32_t c, uint32_t *out) {
    uint32_t off=offset(v,c);
    if (v->cache_only || !v->type || (v->type==12 && off%512==511)) return fat_get_cluster(v,c,out);
    fs_read_chain_step();
    if (c>=v->clusters+2) return corrupt(v,"fat_bounds",c);
    FS_WORK(FS_WORK_FAT_ENTRY,v->dev->logical,1);
    if (!(++r->decodes & 511u)) { fs_service(); r->loaded=UINT64_MAX; }
    uint64_t s=v->reserved+(uint64_t)v->active_fat*v->fat_sectors+off/512;
    if (s!=r->loaded) {
        FS_WORK(FS_WORK_FAT_READ,v->dev->logical,1);
        r->loaded=UINT64_MAX;
        /* 128 FAT32 entries already describe 512 KiB at 4 KiB/cluster.
         * Fetching 128 FAT sectors would displace data and reread the
         * distant metadata after eviction. Keep cancellation and overlays. */
        int e=readsec_mode(v,s,r->b,r->stream);
        if (e) return e;
        r->loaded=s; fs_read_fat_sector();
    }
    uint32_t x=v->type==32 ? fs_rd32(r->b+off%512) : fs_rd16(r->b+off%512);
    if (v->type==12 && (c&1)) x>>=4;
    *out=x&mask(v); return 0;
}
/* hops links after c (c already validated). */
static int chain_from(struct fat_volume *v, uint32_t c, uint32_t hops, uint32_t *out) {
    struct fat_link_reader r={.loaded=UINT64_MAX};
    for (uint32_t i=0;i<hops;i++) {
        FS_WORK(FS_WORK_CHAIN,v->dev->logical,1);
        uint32_t n; int e=link_next(v,&r,c,&n); if (e) return e;
        if (eoc(v,n)) return -FS_ENOENT;
        if (!valid(v,n)) return corrupt(v,"chain_link",n);
        c=n;
    }
    *out=c; return 0;
}
static int chain_at(struct fat_volume *v, uint32_t first, uint32_t index, uint32_t *out) {
    if (index>=v->clusters || !valid(v,first)) return corrupt(v,"chain_bounds",first);
    return chain_from(v,first,index,out);
}
/* f3-51c chain generations. Issued under the volume reservation that also
 * serializes every lookup and FAT mutation of this volume; a remount starts
 * again from zero, but every description and identity of the former mount
 * already fails with EIO before it could follow a cursor. */
static uint64_t chain_stamp(struct fat_volume *v) {
    /* f1-89: unique and monotonic without a guard. Lookups decode entries
     * outside the publication guard; one guard step per decoded entry was
     * both a reader restart source and a hold per directory slot. */
    struct fat_volume *source=v->transaction ? v->transaction->source : v;
    return __atomic_add_fetch(&source->chain_stamp,1,__ATOMIC_RELAXED);
}
static bool position_valid(struct fat_volume *v,const struct fat_entry *file,
                           uint64_t generation,uint32_t first,uint32_t index,uint32_t cluster) {
    return first && first==file->first && generation==file->chain_generation &&
        index<v->clusters && valid(v,cluster) && (index || cluster==first);
}
static bool cursor_valid(struct fat_volume *v, const struct fat_entry *file, const struct fat_cursor *c) {
    return c && position_valid(v,file,c->generation,c->first,c->index,c->cluster);
}
static bool write_cursor_valid(struct fat_volume *v,const struct fat_entry *file) {
    const struct fat_write_cursor *c=&file->write_cursor;
    return position_valid(v,file,c->generation,c->first,c->index,c->cluster);
}
/* Writes retain MS-DOS FNDCLUS positioning semantics: nearest current
 * position at or before the target, otherwise the first cluster. */
static int file_cluster(struct fat_volume *v, const struct fat_entry *file,
                        const struct fat_cursor *cursor, uint32_t index, uint32_t *out) {
    if (index>=v->clusters || !valid(v,file->first)) return corrupt(v,"chain_bounds",file->first);
    uint32_t from=file->first, at=0;
    if (cursor_valid(v,file,cursor) && cursor->index<=index) { from=cursor->cluster; at=cursor->index; }
    if (write_cursor_valid(v,file) && file->write_cursor.index<=index && file->write_cursor.index>=at) {
        from=file->write_cursor.cluster; at=file->write_cursor.index;
    }
    return chain_at(v,from,index-at,out);
}
static void cursor_set(struct fat_cursor *cursor, const struct fat_entry *file, uint32_t index, uint32_t cluster) {
    if (!cursor) return;
    if (cursor->generation!=file->chain_generation || cursor->first!=file->first)
        *cursor=(struct fat_cursor){.generation=file->chain_generation,.first=file->first};
    cursor->index=index; cursor->cluster=cluster;
}
/* A run maps file indices to a verified arithmetic sequence of clusters.
 * Stride 1 is physically contiguous; stride 2 also compresses interleaved
 * allocation without pretending it can be transferred as one device run. */
static uint32_t run_cluster(const struct fat_cursor_run *r,uint32_t delta) {
    return (uint32_t)((int64_t)r->cluster+(int64_t)delta*r->stride);
}
/* Learn only a verified position or link. Merge matching mappings, retaining
 * at most eight recent runs. A singleton has no stride until a link proves it. */
static void cursor_record(struct fat_cursor *cursor,uint32_t index,uint32_t cluster,uint32_t count,int32_t stride) {
    if (!cursor) return;
    struct fat_cursor_run run={index,cluster,count,stride}; unsigned slot=FAT_CURSOR_RUNS-1;
    for (unsigned i=0;i<FAT_CURSOR_RUNS;i++) {
        const struct fat_cursor_run *r=&cursor->runs[i];
        if (!r->count) { slot=i; break; }
        bool same=count==1 || r->count==1 || stride==r->stride;
        if (!same) continue;
        /* A singleton inside an existing run refreshes it. A two-cluster
         * link can establish the stride of a previously known singleton. */
        if (r->index<=index && index-r->index<=r->count) {
            struct fat_cursor_run merged=*r;
            if (merged.count==1) merged.stride=stride;
            if (cluster!=run_cluster(&merged,index-r->index)) continue;
            uint32_t end=index-r->index+count;
            if (merged.count<end) merged.count=end;
            run=merged; slot=i; break;
        }
        if (index<=r->index && r->index-index<=count) {
            if (count==1) run.stride=r->stride;
            if (r->cluster!=run_cluster(&run,r->index-index)) continue;
            uint32_t end=r->index-index+r->count;
            if (run.count<end) run.count=end;
            slot=i; break;
        }
    }
    for (unsigned i=slot;i;i--) cursor->runs[i]=cursor->runs[i-1];
    cursor->runs[0]=run;
}
/* Linux v6.12 fs/fat/cache.c: retain only verified mappings. Read the
 * remaining consecutive links from this same FAT sector before discarding
 * the snapshot. Never cross EOF or diagnose an undemanded bad link. */
static void cursor_extend(struct fat_volume *v,const struct fat_entry *file,struct fat_cursor *cursor,
                          struct fat_link_reader *reader,uint32_t index,uint32_t c) {
    if (!reader->stream || reader->loaded==UINT64_MAX || !file->size || !v->spc) return;
    uint32_t last=(file->size-1)/((uint32_t)v->spc*512), first=c;
    uint64_t base=v->reserved+(uint64_t)v->active_fat*v->fat_sectors;
    while (index<last && index+1<v->clusters && base+c/128==reader->loaded) {
        fs_read_chain_step();
        FS_WORK(FS_WORK_FAT_ENTRY,false,1);
        uint32_t next=fs_rd32(reader->b+(c%128)*4)&mask(v);
        if (next!=c+1 || !valid(v,next)) break;
        c=next; index++;
    }
    if (c!=first) cursor_record(cursor,index-(c-first),first,c-first+1,1);
}
static bool cursor_run_valid(struct fat_volume *v,const struct fat_cursor_run *r) {
    if (!r->count || r->index>=v->clusters || r->count>v->clusters-r->index || !valid(v,r->cluster)) return false;
    int64_t last=(int64_t)r->cluster+(int64_t)(r->count-1)*r->stride;
    return (r->count==1 || r->stride) && last>=2 && last<(int64_t)v->clusters+2;
}
/* A cached read in the current cluster or the most recent verified run
 * needs no exchange with the identity's shared runs/checkpoints. */
bool fat_cursor_covers(struct fat_volume *v,const struct fat_entry *file,const struct fat_cursor *cursor,
                       uint64_t pos,size_t bytes) {
    unsigned cb=(unsigned)v->spc*512u;
    if (!cb || pos>=file->size || !cursor_valid(v,file,cursor) || bytes>cb-(uint32_t)pos%cb) return false;
    uint32_t index=(uint32_t)pos/cb;
    const struct fat_cursor_run *r=&cursor->runs[0];
    return index==cursor->index || (index>=r->index && index-r->index<r->count && cursor_run_valid(v,r));
}
/* The nearest known position at or before index: the cursor position, the
 * entry's write position or the end of any cached run, else the first
 * cluster. Returns its index; *from is its cluster. */
static uint32_t cursor_near(struct fat_volume *v, const struct fat_entry *file,
                            const struct fat_cursor *cursor, uint32_t index, uint32_t *from) {
    uint32_t at=0; *from=file->first;
    bool known=cursor_valid(v,file,cursor);
    if (known && cursor->index==index) { *from=cursor->cluster; return index; }
    if (known && cursor->index<index) { *from=cursor->cluster; at=cursor->index; }
    if (write_cursor_valid(v,file) && file->write_cursor.index<=index && file->write_cursor.index>=at) {
        *from=file->write_cursor.cluster; at=file->write_cursor.index;
    }
    for (unsigned j=0;known && j<FAT_CURSOR_RUNS;j++) {
        const struct fat_cursor_run *r=&cursor->runs[j];
        if (!cursor_run_valid(v,r) || r->index>index) continue;
        uint32_t delta=index-r->index; if (delta>=r->count) delta=r->count-1;
        if (r->index+delta>=at) {
            at=r->index+delta; *from=run_cluster(r,delta);
            if (at==index) break;
        }
    }
    return at;
}
/* fx-chainwalk round 2: a chain of FAT_SHARE_CLUSTERS or more clusters gets
 * one checkpoint slot per 1<<shift clusters, at most FAT_POINTS_MAX slots. */
_Static_assert(sizeof(struct fat_points)+FAT_POINTS_MAX*sizeof(uint32_t)<=KHEAP_MAX_REQUEST,"checkpoint table kheap class");
static bool points_geometry(struct fat_volume *v, const struct fat_entry *file, uint32_t *shift, uint32_t *count) {
    uint32_t cb=(uint32_t)v->spc*512u;
    if (!cb || !valid(v,file->first) || !file->size) return false;
    uint32_t clusters=(file->size-1u)/cb+1u;
    if (clusters<FAT_SHARE_CLUSTERS) return false;
    *shift=FAT_POINT_SHIFT;
    while (((clusters-1u)>>*shift)+1u>FAT_POINTS_MAX) ++*shift;
    *count=((clusters-1u)>>*shift)+1u; return true;
}
static bool points_valid(struct fat_volume *v, const struct fat_entry *file, const struct fat_points *p) {
    uint32_t shift,count;
    return p && p->first==file->first && p->generation==file->chain_generation &&
        points_geometry(v,file,&shift,&count) && p->shift==shift && p->count==count;
}
/* Position at the nearest known cluster at or before index, including the
 * end of every cached run. Unknown links are still decoded and validated.
 * Initial learning is O(distance); subsequent random reads within retained
 * runs use O(FAT_CURSOR_RUNS) arithmetic, independent of file size. A table
 * lent through the reader's view records every checkpoint the walk verifies. */
static int read_cluster(struct fat_volume *v, const struct fat_entry *file,
                        struct fat_cursor *cursor, uint32_t index, uint32_t *out) {
    if (!cursor || !valid(v,file->first) || index>=v->clusters) return file_cluster(v,file,cursor,index,out);
    if (!cursor_valid(v,file,cursor))
        *cursor=(struct fat_cursor){.generation=file->chain_generation,.first=file->first,.cluster=file->first};
    uint32_t from,at=cursor_near(v,file,cursor,index,&from);
    cursor_record(cursor,at,from,1,0);
    struct fat_points *lent=points_valid(v,file,v->points) ? v->points : 0;
    uint32_t mask=lent ? (1u<<lent->shift)-1u : 0;
    uint32_t c=from;
    /* fx-q3io: links come from the held FAT sector (link_next). Each run of
     * equal strides is recorded once, as the per-link records would merge
     * it: the same verified mapping, one cursor_record per stretch. */
    struct fat_link_reader reader={.loaded=UINT64_MAX,
        .stream=index-at==1 && v->type==32 && !v->cache_only && !v->dev->logical && v->cache && v->cache->adaptive};
    uint32_t run_index=at, run_first=from, run_count=1; int32_t run_stride=0;
    int e=0;
    for (uint32_t i=at;i<index;i++) {
        if (lent && !(i&mask) && (i>>lent->shift)<lent->count) lent->cluster[i>>lent->shift]=c;
        FS_WORK(FS_WORK_CHAIN,v->dev->logical,1);
        uint32_t n; if ((e=link_next(v,&reader,c,&n))) break;
        if (eoc(v,n)) { e=-FS_ENOENT; break; }
        if (!valid(v,n)) { e=corrupt(v,"chain_link",n); break; }
        int32_t stride=(int32_t)n-(int32_t)c;
        if (run_count==1) { run_index=i; run_first=c; run_stride=stride; run_count=2; }
        else if (stride==run_stride) run_count++;
        else {
            cursor_record(cursor,run_index,run_first,run_count,run_stride);
            run_index=i; run_first=c; run_stride=stride; run_count=2;
        }
        c=n;
    }
    if (run_count>1) cursor_record(cursor,run_index,run_first,run_count,run_stride);
    if (e) return e;
    cursor_extend(v,file,cursor,&reader,index,c);
    if (lent && !(index&mask) && (index>>lent->shift)<lent->count) lent->cluster[index>>lent->shift]=c;
    *out=c; return 0;
}
/* Span and speculative planning follow the same verified run mappings.
 * Leave the demand cursor position to read_span; a planner only learns runs. */
static int read_next_cluster(struct fat_volume *v,const struct fat_entry *file,
                             struct fat_cursor *cursor,uint32_t index,uint32_t c,uint32_t *next) {
    if (cursor_valid(v,file,cursor)) {
        for (unsigned i=0;i<FAT_CURSOR_RUNS;i++) {
            const struct fat_cursor_run *r=&cursor->runs[i];
            if (cursor_run_valid(v,r) && index>=r->index && index-r->index+1<r->count &&
                c==run_cluster(r,index-r->index)) { *next=run_cluster(r,index-r->index+1); return 0; }
        }
    }
    struct fat_link_reader reader={.loaded=UINT64_MAX,
        .stream=cursor && v->type==32 && !v->cache_only && !v->dev->logical && v->cache && v->cache->adaptive};
    int e=reader.stream ? link_next(v,&reader,c,next) : fat_get_cluster(v,c,next);
    if (!e && valid(v,*next)) {
        cursor_record(cursor,index,c,2,(int32_t)*next-(int32_t)c);
        cursor_extend(v,file,cursor,&reader,index+1,*next);
    }
    return e;
}
void fat_cursor_share(struct fat_volume *v,const struct fat_entry *file,struct fat_cursor *into,const struct fat_cursor *from) {
    if (!into || !from || !cursor_valid(v,file,from)) return;
    if (!cursor_valid(v,file,into)) { *into=*from; return; }
    uint32_t index=into->index,cluster=into->cluster;
    for (unsigned i=FAT_CURSOR_RUNS;i--;) {
        const struct fat_cursor_run *r=&from->runs[i];
        if (cursor_run_valid(v,r)) cursor_record(into,r->index,r->cluster,r->count,r->stride);
    }
    into->index=index; into->cluster=cluster;
}
uint32_t fat_cursor_reach(const struct fat_cursor *c) {
    uint32_t reach=c->index;
    for (unsigned i=0;i<FAT_CURSOR_RUNS;i++)
        if (c->runs[i].count && c->runs[i].index+c->runs[i].count-1>reach) reach=c->runs[i].index+c->runs[i].count-1;
    return reach;
}
/* fx-chainwalk round 2: the runs map every index from 0 to the furthest one
 * they know without a gap, so checkpoints would add nothing. */
static bool runs_cover(struct fat_volume *v, const struct fat_entry *file, const struct fat_cursor *c) {
    if (!cursor_valid(v,file,c)) return false;
    uint32_t next=0;
    for (bool grown=true;grown;) {
        grown=false;
        for (unsigned i=0;i<FAT_CURSOR_RUNS;i++) {
            const struct fat_cursor_run *r=&c->runs[i];
            if (cursor_run_valid(v,r) && r->index<=next && r->index+r->count>next) { next=r->index+r->count; grown=true; }
        }
    }
    for (unsigned i=0;i<FAT_CURSOR_RUNS;i++)
        if (cursor_run_valid(v,&c->runs[i]) && c->runs[i].index+c->runs[i].count>next) return false;
    return next>0;
}
size_t fat_points_bytes(struct fat_volume *v, const struct fat_entry *file) {
    uint32_t shift,count;
    return points_geometry(v,file,&shift,&count) ? sizeof(struct fat_points)+(size_t)count*sizeof(uint32_t) : 0;
}
void fat_points_init(struct fat_volume *v, const struct fat_entry *file, struct fat_points *p) {
    uint32_t shift=0,count=0;
    if (!points_geometry(v,file,&shift,&count)) { memset(p,0,sizeof(*p)); return; }
    *p=(struct fat_points){.generation=file->chain_generation,.first=file->first,.shift=shift,.count=count};
    memset(p->cluster,0,(size_t)count*sizeof(uint32_t));
}
bool fat_share_import(struct fat_volume *v, const struct fat_entry *file, struct fat_cursor *into,
                      const struct fat_share *from, uint64_t pos) {
    uint32_t shift,count,cb=(uint32_t)v->spc*512u;
    if (!into || pos>=file->size || !points_geometry(v,file,&shift,&count)) {
        if (into && from) fat_cursor_share(v,file,into,&from->runs);
        return false;
    }
    if (from) fat_cursor_share(v,file,into,&from->runs);
    uint32_t index=(uint32_t)(pos/cb),cluster,at=cursor_near(v,file,into,index,&cluster);
    const struct fat_points *p=from && points_valid(v,file,from->points) ? from->points : 0;
    for (uint32_t k=index>>shift;p && index-at>=(1u<<shift) && (k<<shift)>at;k--) {
        uint32_t c=p->cluster[k];
        if (c && valid(v,c)) {
            if (!cursor_valid(v,file,into))
                *into=(struct fat_cursor){.generation=file->chain_generation,.first=file->first,.cluster=file->first};
            cursor_record(into,k<<shift,c,1,0); at=k<<shift; break;
        }
    }
    return index-at>=(1u<<shift);
}
struct fat_points *fat_share_merge(struct fat_volume *v, const struct fat_entry *file, struct fat_share *s,
                                   const struct fat_cursor *from, struct fat_points **lent) {
    struct fat_points *drop=0,*p=lent ? *lent : 0;
    if (!s) return 0;
    if (s->points && !points_valid(v,file,s->points)) { drop=s->points; s->points=0; }
    if (from) fat_cursor_share(v,file,&s->runs,from);
    if (!p || !points_valid(v,file,p)) return drop;
    if (s->points) {
        for (uint32_t k=0;k<p->count;k++) if (p->cluster[k] && !s->points->cluster[k]) s->points->cluster[k]=p->cluster[k];
        return drop;
    }
    bool learned=false;
    for (uint32_t k=0;k<p->count && !learned;k++) learned=p->cluster[k]!=0;
    if (learned && !runs_cover(v,file,&s->runs)) { s->points=p; *lent=0; }
    return drop;
}
/* fx-q3io: FAT_TX_WRITE changes a chain only at its end (write_span links
 * new clusters after the old tail; data overwrites never relink), so a share
 * exact for the chain before the append stays exact for every index it
 * knows. Rebind it to the new generation instead of relearning the file. A
 * checkpoint table keeps its slots when the stride is unchanged (copied into
 * *grown, sized by the caller for the new length, which is then adopted and
 * set to null); otherwise it is dropped. Returns the table the caller frees;
 * the caller also frees *grown when it is still set. */
struct fat_points *fat_share_append(struct fat_volume *v, const struct fat_entry *file, struct fat_share *s,
                                    uint32_t first, uint64_t generation, struct fat_points **grown) {
    if (!s || !first || file->first!=first || file->chain_generation==generation) return 0;
    if (s->runs.first!=first || s->runs.generation!=generation) return 0;
    s->runs.generation=file->chain_generation;
    struct fat_points *old=s->points; s->points=0;
    if (!old) return 0;
    uint32_t shift,count;
    if (old->first!=first || old->generation!=generation || !grown || !*grown ||
        !points_geometry(v,file,&shift,&count) || shift!=old->shift || count<old->count) return old;
    fat_points_init(v,file,*grown);
    memcpy((*grown)->cluster,old->cluster,(size_t)old->count*sizeof(uint32_t));
    s->points=*grown; *grown=0; return old;
}
void fat_share_restamp(const struct fat_entry *file, struct fat_share *s) {
    if (!s || !file->first || s->runs.first!=file->first) return;
    s->runs.generation=file->chain_generation;
    if (s->points && s->points->first==file->first) s->points->generation=file->chain_generation;
}
static int dir_sector(struct fat_volume *v, uint32_t dir, uint32_t index, uint32_t *sec) {
    if (!dir && v->type!=32) {
        if (index>=v->root_entries) return -FS_ENOENT;
        *sec=v->root_sector+index/16; return 0;
    }
    uint32_t c; int e=chain_at(v,dir ? dir : v->root,index/(16u*v->spc),&c); if (e) return e;
    *sec=cluster_sector(v,c)+(index/16)%v->spc; return 0;
}
static int dir_read(struct fat_volume *v, uint32_t dir, uint32_t i, uint8_t out[32]) {
    FS_WORK(FS_WORK_DIR_READ,v->dev->logical,1);
    uint32_t s; uint8_t b[512]; int e=dir_sector(v,dir,i,&s); if (e) return e;
    if ((e=readsec(v,s,b))) return e; memcpy(out,b+(i%16)*32,32); return 0;
}
static int dir_write(struct fat_volume *v, uint32_t dir, uint32_t i, const uint8_t in[32]) {
    uint32_t s; uint8_t b[512]; int e=dir_sector(v,dir,i,&s); if (e) return e;
    FS_WORK(FS_WORK_DIR_READ,v->dev->logical,1);
    if ((e=readsec(v,s,b))) return write_error(v,e);
    memcpy(b+(i%16)*32,in,32); return writesec(v,s,b);
}
/* f1-93b: one directory walk (a step, a lookup, an alias scan). It keeps
 * the cluster of the last slot range and the last sector read, so a scan
 * costs one FAT decode per cluster and one sector read per 16 slots instead
 * of a chain walk from the start and a sector read for every slot. Only
 * readers use it: nothing the walk itself writes can stale it. */
struct dir_position { uint32_t index, cluster; };
struct dir_walk {
    struct fat_dir_hint *hint;
    uint32_t first;
    /* at[0]: the cluster of the last slot read; at[1]: the one before it,
     * where an entry (LFN slots) that a section did not finish began. */
    struct dir_position at[2];
    unsigned located; /* valid entries of at[] */
    bool buffered;
    /* fx-fatrace: the names policy of this walk (the volume's strict_names,
     * or a caller's own policy for one call: native_layout_fat.inc), and
     * the last slot read (index and bytes), which the next step of the same
     * walk takes as the slot before its first one (next_entry). */
    bool strict, has_last;
    uint32_t last_index;
    uint8_t last[32];
    uint64_t sector;
    uint8_t data[512];
};
static uint32_t dir_first(struct fat_volume *v, uint32_t dir) { return dir ? dir : v->root; }
static bool fixed_root(struct fat_volume *v, uint32_t dir) { return !dir && v->type!=32; }
static void walk_begin(struct dir_walk *w, struct fat_volume *v, uint32_t dir, struct fat_dir_hint *hint) {
    w->hint=hint; w->located=0; w->buffered=false; w->first=fixed_root(v,dir) ? 0 : dir_first(v,dir);
    w->strict=v->strict_names; w->has_last=false;
    if (hint && hint->valid && !fixed_root(v,dir) && hint->first==w->first &&
        hint->sequence==v->mutation_sequence && hint->generation==v->dev->media_generation &&
        hint->index<v->clusters && valid(v,hint->cluster)) {
        w->at[0]=(struct dir_position){hint->index,hint->cluster}; w->located=1;
    }
}
/* resume: the slot the next step starts at. fx-bigfolders: keep the most
 * advanced position at or before resume's cluster (walk_sector never uses a
 * later one). Always keeping the older of two positions froze the hint at
 * the first cluster boundary a step crossed whenever no entry straddled one
 * (8.3-only names): every later step walked the chain from there, 78 million
 * link decodes for 50,000 entries with 512-byte clusters. The older position
 * still serves a section that stopped inside an entry begun in the previous
 * cluster (resume=settled). */
static void walk_end(struct dir_walk *w, struct fat_volume *v, uint32_t resume) {
    if (!w->hint || !w->located) return;
    /* fx-fatrace: the next step reads the slot before resume first
     * (next_entry): keep the position of that slot's cluster, one link
     * before resume's own when resume starts a cluster. */
    uint32_t ci=(resume ? resume-1 : 0)/(16u*v->spc);
    const struct dir_position *p=0;
    for (unsigned i=0;i<w->located;i++) if (w->at[i].index<=ci && (!p || w->at[i].index>p->index)) p=&w->at[i];
    if (!p) p=&w->at[w->located-1];
    *w->hint=(struct fat_dir_hint){.sequence=v->mutation_sequence,.generation=v->dev->media_generation,
        .first=w->first,.index=p->index,.cluster=p->cluster,.valid=true};
}
static int walk_sector(struct fat_volume *v, struct dir_walk *w, uint32_t dir, uint32_t index, uint32_t *sec) {
    if (fixed_root(v,dir)) return dir_sector(v,dir,index,sec);
    uint32_t ci=index/(16u*v->spc), c;
    if (ci>=v->clusters) return corrupt(v,"chain_bounds",w->first);
    const struct dir_position *from=0;
    for (unsigned i=0;i<w->located;i++) if (w->at[i].index<=ci && (!from || w->at[i].index>from->index)) from=&w->at[i];
    int e=from ? chain_from(v,from->cluster,ci-from->index,&c) : chain_at(v,w->first,ci,&c);
    if (e) return e;
    if (!w->located || w->at[0].index!=ci) {
        if (w->located) { w->at[1]=w->at[0]; w->located=2; } else w->located=1;
        w->at[0]=(struct dir_position){ci,c};
    }
    *sec=cluster_sector(v,c)+(index/16)%v->spc; return 0;
}
static int walk_read(struct fat_volume *v, struct dir_walk *w, uint32_t dir, uint32_t i, uint8_t out[32]) {
    uint32_t s; int e=walk_sector(v,w,dir,i,&s); if (e) return e;
    if (!w->buffered || w->sector!=s) {
        FS_WORK(FS_WORK_DIR_READ,v->dev->logical,1);
        w->buffered=false;
        if (v->cache_only && v->cache_progress && (e=cache_charge(v,2))) return e;
        if ((e=readsec(v,s,w->data))) return e;
        w->sector=s; w->buffered=true;
        if (v->cache_only) v->cache_progress=true;
    }
    memcpy(out,w->data+(i%16)*32,32);
    memcpy(w->last,out,32); w->last_index=i; w->has_last=true;
    return 0;
}
static uint8_t checksum(const uint8_t *s) {
    uint8_t x=0; for (unsigned i=0;i<11;i++) x=(uint8_t)((x>>1)|((x&1)<<7)) + s[i]; return x;
}
static const uint8_t lfn_offsets[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
static int alias_decode(const uint8_t *b, char out[40]) {
    uint16_t u[12]; unsigned n=0;
    for (unsigned i=0;i<11;i++) {
        if (i==8 && b[8]!=' ') u[n++]='.';
        if (b[i]==' ') continue;
        uint16_t c=path_from_cp437(i==0 && b[i]==5 ? 0xe5 : b[i]);
        if (c>='A' && c<='Z' && (b[12]&(i<8 ? 8 : 16))) c+=32;
        u[n++]=c;
    }
    return path_from_ucs2(u,n,out,40);
}
static void decode_entry(struct fat_volume *v, const uint8_t b[32], struct fat_entry *e) {
    e->chain_generation=chain_stamp(v); /* f3-51c: a fresh copy never adopts an older cursor */
    e->attr=b[11]; e->first=fs_rd16(b+26); if (v->type==32) e->first|=(uint32_t)fs_rd16(b+20)<<16;
    e->size=fs_rd32(b+28); e->times.create_tenths=b[13]; e->times.create_time=fs_rd16(b+14);
    e->times.create_date=fs_rd16(b+16); e->times.access_date=fs_rd16(b+18);
    e->times.write_time=fs_rd16(b+22); e->times.write_date=fs_rd16(b+24);
}
static void encode_entry(struct fat_volume *v, uint8_t b[32], const struct fat_entry *e) {
    b[11]=e->attr; b[13]=e->times.create_tenths; fs_wr16(b+14,e->times.create_time);
    fs_wr16(b+16,e->times.create_date); fs_wr16(b+18,e->times.access_date);
    fs_wr16(b+20,v->type==32 ? (uint16_t)(e->first>>16) : 0);
    fs_wr16(b+22,e->times.write_time); fs_wr16(b+24,e->times.write_date);
    fs_wr16(b+26,(uint16_t)e->first); fs_wr32(b+28,e->size);
}
/* fx-fatrace: the slot types of a directory walk. A long-name slot, and a
 * live short entry that can own one (never a volume label). */
static bool lfn_slot(const uint8_t *b) { return b[0] && b[0]!=0xe5 && b[11]==15; }
static bool owner_slot(const uint8_t *b) { return b[0] && b[0]!=0xe5 && b[11]!=15 && !(b[11]&FAT_ATTR_VOLUME); }
/* b continues p, the slot before it, inside one long name: p is a long-name
 * slot and b is the next one (ordinal one lower, same checksum, not a first
 * slot) or, after ordinal 1, the short entry whose checksum p carries. A
 * run of such slots is at most 32 long (ordinals are five bits). */
static bool slot_continues(const uint8_t p[32], const uint8_t b[32]) {
    if (!lfn_slot(p)) return false;
    unsigned ord=p[0]&31u;
    if (lfn_slot(b)) return !(b[0]&64) && ord>1 && (b[0]&31u)==ord-1 && b[13]==p[13];
    return ord==1 && owner_slot(b) && checksum(b)==p[13];
}
/* One directory step from *cursor: the next entry, or -FS_ENOENT at the end.
 * fx-fatrace (upd13t acc-indexed-ddraw-640, Illegal byte sequence): a name
 * change publishes more than one state, and a reader may see any of them
 * (create: the long-name slots, then the short entry, publish_names();
 * unlink: the short entry, then the long-name slots, unlink_entry()), and a
 * crash between those publications leaves the same slots on disk. Long-name
 * slots that end at a free slot, the end of the directory, a volume label or
 * the first slot of another long name own nothing and name nothing: they are
 * skipped (counted as observations), even under strict names. The Microsoft
 * FAT specification 1.03 calls them orphans ("If long entries are found
 * without being paired with a valid short entry, they are termed orphans";
 * a deleted file's long name "is simply orphaned"). Strict names (the policy
 * volume) still refuse, with -FS_EILSEQ, a live short entry directly behind
 * long-name slots that are not its own valid long name: that entry would
 * otherwise be reported under its 8.3 alias.
 * A step that starts inside an entry, whose slots began before *cursor
 * (the slot before *cursor continues into the first one), was created after
 * the earlier step that returned *cursor passed that place: it is skipped,
 * as POSIX readdir may omit an entry added during the listing, and never
 * reported by its alias or as damage. The slot before *cursor is the walk's
 * last slot (fat_lookup, alias_pass) or read once.
 * *settled: a slot that does not continue the slot before it, at or before
 * the entry being decoded (every slot before it is decided): a cache-only
 * section that stopped resumes there and decodes exactly as an unbroken walk
 * (a run of continuing slots is bounded, so every section still settles at
 * least one entry, f1-93b). */
static __attribute__((noinline)) int next_entry(struct fat_volume *v, uint32_t dir, uint32_t *cursor,
                                                struct fat_entry *entry, bool labels, struct dir_walk *w, uint32_t *settled) {
    uint16_t name[260]; unsigned expected=0,total=0; uint8_t sum=0; uint32_t start=0;
    uint64_t limit=dir || v->type==32 ? (uint64_t)v->clusters*v->spc*16 : v->root_entries;
    if (limit>UINT32_MAX) limit=UINT32_MAX;
    *settled=*cursor;
    /* run: the slot before this one is a long-name slot; skip: inside an
     * entry that began before the step's first slot. */
    bool strict=w->strict, run=false, skip=false, have_prev=false; uint8_t prev[32];
    if (*cursor && *cursor<limit) {
        if (w->has_last && w->last_index==*cursor-1) memcpy(prev,w->last,32);
        else { int e=walk_read(v,w,dir,*cursor-1,prev); if (e) return e; }
        have_prev=true; run=lfn_slot(prev);
    }
    for (bool first=true;*cursor<limit;first=false) {
        uint8_t b[32]; uint32_t i=*cursor; int e=walk_read(v,w,dir,i,b); if (e) return e;
        (*cursor)++;
        bool cont=have_prev && slot_continues(prev,b);
        memcpy(prev,b,32); have_prev=true;
        if (!cont) *settled=i;
        if (first && cont) skip=true;
        if (skip) {
            if (cont) { if (!lfn_slot(b)) skip=run=false; continue; } /* its owner ends the skip */
            skip=false;
        }
        if (!b[0]) { if (total) v->lfn_orphans++; return -FS_ENOENT; }
        if (b[0]==0xe5) { if (total) v->lfn_orphans++; expected=total=0; run=false; continue; }
        if (b[11]==15) {
            unsigned ord=b[0]&31; run=true;
            if (b[0]&64) { if (total) v->lfn_orphans++; total=expected=ord; sum=b[13]; start=i; memset(name,0xff,sizeof(name)); }
            if (!ord || ord>20 || ord!=expected || b[0]&(0x80|0x20) || b[12] || fs_rd16(b+26) || b[13]!=sum) { v->lfn_invalid++; expected=total=0; continue; }
            for (unsigned k=0;k<13;k++) name[(ord-1)*13+k]=fs_rd16(b+lfn_offsets[k]);
            expected--; continue;
        }
        if (b[11]&FAT_ATTR_VOLUME) {
            if (total) v->lfn_orphans++;
            expected=total=0; run=false;
            if (!labels) continue;
            memset(entry,0,sizeof(*entry)); entry->parent=dir; entry->index=i; entry->lfn_index=i;
            uint16_t label[11]; unsigned length=11;
            while (length && b[length-1]==' ') length--;
            for (unsigned j=0;j<length;j++) label[j]=path_from_cp437(b[j]);
            if (path_from_ucs2(label,length,entry->alias,sizeof(entry->alias))) return -FS_EILSEQ;
            memcpy(entry->name,entry->alias,strlen(entry->alias)+1); decode_entry(v,b,entry); return 0;
        }
        memset(entry,0,sizeof(*entry)); entry->parent=dir; entry->index=i; entry->lfn_index=i;
        if ((e=alias_decode(b,entry->alias))) return corrupt(v,"directory_alias",dir);
        memcpy(entry->name,entry->alias,strlen(entry->alias)+1);
        if (total && !expected && sum==checksum(b)) {
            unsigned n=0; while (n<total*13 && name[n] && name[n]!=0xffff) n++;
            bool ok=n>0 && n<=255;
            if (n<total*13) { if (name[n]!=0) ok=false; for (unsigned k=n+1;k<total*13;k++) if (name[k]!=0xffff) ok=false; }
            if (ok && !path_from_ucs2(name,n,entry->name,sizeof(entry->name)) && !path_validate_name(entry->name,name,&n)) { entry->lfn_index=start; entry->lfn_count=(uint8_t)total; }
            else { v->lfn_invalid++; if (strict) return -FS_EILSEQ; memcpy(entry->name,entry->alias,strlen(entry->alias)+1); }
        } else if (run) {
            /* Damaged long-name slots right before this entry: under strict
             * names never its alias. */
            if (total) { if (expected) v->lfn_orphans++; else v->lfn_bad_checksum++; }
            if (strict) return -FS_EILSEQ;
        }
        decode_entry(v,b,entry); return 0;
    }
    if (!dir && v->type!=32) return -FS_ENOENT;
    /* A directory may fill the entire available chain without a 00 slot.
     * Reaching the walk bound is not proof of a cycle: verify its last link.
     * The cursor cannot represent larger directories; that is a capability
     * limit, not evidence of damaged allocation. */
    if (limit==UINT32_MAX) return -FS_EOPNOTSUPP;
    uint32_t c,n,sector;
    int e=walk_sector(v,w,dir,(uint32_t)(limit-1),&sector); /* the walk's last cluster */
    if (e) return e;
    c=w->at[0].cluster;
    if ((e=fat_get_cluster(v,c,&n))) return e;
    return eoc(v,n) ? -FS_ENOENT : corrupt(v,"directory_limit",c);
}
int fat_next(struct fat_volume *v,uint32_t dir,uint32_t *cursor,struct fat_entry *entry) {
    struct dir_walk w; uint32_t settled; walk_begin(&w,v,dir,0);
    return next_entry(v,dir,cursor,entry,false,&w,&settled);
}
int fat_next_dos(struct fat_volume *v,uint32_t dir,uint32_t *cursor,struct fat_entry *entry) {
    struct dir_walk w; uint32_t settled; walk_begin(&w,v,dir,0);
    return next_entry(v,dir,cursor,entry,true,&w,&settled);
}
/* fx-fatrace: strict is the names policy of this one lookup (a caller's own
 * policy never changes the shared volume's strict_names). */
static int lookup_policy(struct fat_volume *v, uint32_t dir, const char *name, struct fat_entry *e, bool strict) {
    context(v,name);
    struct dir_walk w; walk_begin(&w,v,dir,0); w.strict=strict;
    uint32_t i=0, settled; int err;
    while (!(err=next_entry(v,dir,&i,e,false,&w,&settled))) if (path_equal(name,e->name) || path_equal(name,e->alias)) return 0;
    return err;
}
int fat_lookup(struct fat_volume *v, uint32_t dir, const char *name, struct fat_entry *e) {
    return lookup_policy(v,dir,name,e,v->strict_names);
}
static int update(struct fat_volume *v, const struct fat_entry *e) {
    int stage_error=publication_stage(v,FAT_P_DIRECTORY); if (stage_error) return stage_error;
    if (e->index==UINT32_MAX && !(e->attr&FAT_ATTR_DIR)) {
        /* Open-unlinked entries still own a chain. Publish their volatile
         * replacement before reclamation, even if a later barrier fails. */
        struct fat_transaction *t=v->transaction;
        if (!t) return 0;
        int err=barrier(v); if (err) return err;
        if ((err=transaction_enter_wait(t))) return err;
        const struct fat_entry *old=&t->meta->original, *now=t->target;
        if (!t->target_initialized || !now || now->parent!=old->parent || now->index!=old->index ||
            now->first!=old->first || now->size!=old->size || now->chain_generation!=old->chain_generation)
            err=-FS_EAGAIN;
        else if (t->source->mutation_sequence==UINT64_MAX) err=-FS_EIO;
        else {
            *t->target=*e; t->meta->original=*e;
            t->sequence=++t->source->mutation_sequence;
            if (t->on_visible) t->on_visible(t->visible_ctx,e);
        }
        t->guard.leave(t->guard.ctx);
        return err;
    }
    uint8_t b[32]; int err=dir_read(v,e->parent,e->index,b); if (err) return write_error(v,err);
    encode_entry(v,b,e); if ((err=dir_write(v,e->parent,e->index,b))) return err;
    if (v->transaction) { v->transaction->meta->visible=*e; v->transaction->visible_pending=true; }
    return barrier(v);
}
static int hints_write(struct fat_volume *v) {
    if (v->type!=32 || !v->fsinfo) return 0;
    int stage_error=publication_stage(v,FAT_P_FSINFO); if (stage_error) return stage_error;
    uint8_t b[512]; int e=readsec(v,v->fsinfo,b); if (e) return write_error(v,e);
    /* fx-17b: while the count is unknown FSInfo keeps saying so
     * (FSI_Free_Count 0xFFFFFFFF), never the provisional bound. */
    bool unknown=v->free_unknown || (v->transaction && v->transaction->source->free_unknown);
    fs_wr32(b+488,unknown ? 0xffffffffu : v->free_clusters); fs_wr32(b+492,v->next_free);
    return writesec(v,v->fsinfo,b);
}
static int hints(struct fat_volume *v) {
    if (v->type!=32 || !v->fsinfo) return 0;
    int e=hints_write(v); return e ? e : barrier(v);
}
static int release_chain(struct fat_volume *v, uint32_t c) {
    int stage_error=publication_stage(v,FAT_P_RECLAIM); if (stage_error) return stage_error;
    for (uint32_t i=0;c && i<v->clusters;i++) {
        if (!valid(v,c)) return corrupt(v,"chain_bounds",c);
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return write_error(v,e);
        if (!eoc(v,n) && !valid(v,n)) return corrupt(v,"chain_link",n);
        if ((e=set_cluster(v,c,0))) return e;
        v->free_clusters++; /* fx-fatscan: the hint is not lowered */
        if (eoc(v,n)) return barrier(v);
        c=n;
    }
    return c ? corrupt(v,"chain_cycle",c) : 0;
}
static bool split12(struct fat_volume *v, uint32_t c) { return v->type==12 && offset(v,c)%512==511; }
/* Pressure on held reclamation is serviced outside the publication guard;
 * publish the finite prefix first, then make its cache frontier reusable. */
static int reclaim_checkpoint(struct fat_volume *v) {
    int e=0; struct fat_transaction *t=v->transaction;
    if (t) e=transaction_publish(v,false);
    bool suspended=t && transaction_suspend(t);
    if (!e) e=t ? transaction_durable(v) : cache_barrier_record(v->cache,v->dev,&v->completion);
    if (suspended) transaction_resume(t);
    return e;
}
static bool reclaim_held(struct fat_volume *v, uint32_t c) {
    if (v->dev->logical || v->preparing) return false;
    uint32_t off=offset(v,c); unsigned bit=(v->type==12 && (c&1)) ? 4 : 0;
    return cache_reclaim_held(v->cache,v->dev,v->start+v->reserved+(uint64_t)v->active_fat*v->fat_sectors+off/512,
                              (off%512)*8+bit,v->type==32 ? 28 : v->type);
}
static int allocate(struct fat_volume *v, uint32_t n, bool directory, uint32_t *first) {
    int stage_error=publication_stage(v,FAT_P_CHAIN); if (stage_error) return stage_error;
    *first=0;
    if (!v->dev->logical && !v->preparing && n>fat_free_estimate(v,0)) {
        int e=reclaim_checkpoint(v); if (e) return e;
    }
    uint32_t available=v->free_clusters>v->capacity_reserved ? v->free_clusters-v->capacity_reserved : 0;
    if (n>v->free_clusters || (!v->transaction && n>available)) return -FS_ENOSPC;
    uint32_t tail=0, found=0, start=v->next_free, c=start;
    struct fat_link_reader r={.loaded=UINT64_MAX};
    for (uint32_t scanned=0;scanned<v->clusters && found<n;) {
        if (!valid(v,c)) c=2;
        uint32_t val; int e=link_next(v,&r,c,&val); if (e) return write_error(v,e);
        if (!val && !reclaim_held(v,c) && !(directory && split12(v,c))) {
            r.loaded=UINT64_MAX; /* claims and links below: decode afresh */
            if (v->transaction && v->transaction->allocated==FAT_TX_CLUSTERS) {
                /* allocate() consumes each claim immediately. Once this
                 * detached prefix is durable the FAT itself excludes reuse;
                 * release its in-memory claims before the next bounded set.
                 * fx-fatchain round 2: the barrier's merging publication may
                 * give the writer turn up. Another writer can then claim c,
                 * publish it and retire, so its claim no longer excludes c:
                 * decide on c again from a read under the turn (val,
                 * reclaim_held), without spending scan budget. Claiming the
                 * stale "free" c cross-linked a >1 MiB truncate (replace)
                 * with a concurrent append (test_fatchain allocwin). */
                if ((e=barrier(v))) return e;
                v->transaction->allocated=0;
                continue;
            }
            e=transaction_cluster(v,c); if (e==-FS_EBUSY) { c++; scanned++; continue; } if (e) return e;
            if ((e=set_cluster(v,c,mask(v)))) return e;
            if (tail && (e=set_cluster(v,tail,c))) return e;
            if (!*first) *first=c;
            tail=c; found++; v->free_clusters--;
        }
        c++; scanned++;
    }
    hint_advance(v,start,c);
    if (found!=n) { int e=release_chain(v,*first); *first=0; return e ? e : -FS_ENOSPC; }
    return barrier(v);
}
static int zero_chain(struct fat_volume *v, uint32_t c) {
    int stage_error=publication_stage(v,FAT_P_DATA); if (stage_error) return stage_error;
    uint8_t b[512]; memset(b,0,sizeof(b));
    for (uint32_t i=0;i<v->clusters;i++) {
        /* Only directories are zeroed here (fx-dosclose round 3). */
        for (unsigned s=0;s<v->spc;s++) {
            v->directory_fill=true; int e=writesec(v,cluster_sector(v,c)+s,b); v->directory_fill=false;
            if (e) return e;
        }
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return write_error(v,e);
        if (eoc(v,n)) return barrier(v); if (!valid(v,n)) return corrupt(v,"chain_link",n); c=n;
    }
    return corrupt(v,"chain_cycle",c);
}
/* A one-sector growth intent lives behind the new directory's 00 entry.
 * It is durable before either live FAT link changes, and is erased only
 * after both links are durable. No visible entries can coexist with it.
 * See docs/validation/fx-fatdirgrowth.md. */
static uint32_t dir_growth_crc(const uint8_t *b) {
    uint32_t crc=~0u;
    for (unsigned i=0;i<508;i++) {
        crc^=b[i];
        for (unsigned bit=0;bit<8;bit++) crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));
    }
    return ~crc;
}
static void dir_growth_record(struct fat_volume *v, uint32_t dir, uint32_t tail,
                              uint32_t next, uint32_t old, uint8_t b[512]) {
    memset(b,0,512); memcpy(b+32,"CDGROW1",8);
    fs_wr32(b+40,1); fs_wr32(b+44,v->volume_serial);
    fs_wr32(b+48,v->clusters); fs_wr32(b+52,v->fat_sectors);
    fs_wr32(b+56,dir); fs_wr32(b+60,tail); fs_wr32(b+64,next); fs_wr32(b+68,old);
    fs_wr32(b+72,v->type); fs_wr32(b+76,v->spc);
    fs_wr32(b+80,v->data_sector); fs_wr32(b+84,v->reserved); fs_wr32(b+88,v->fats);
    fs_wr32(b+508,dir_growth_crc(b));
}
/* 1: exact interrupted growth; 0: no proof; negative: I/O error. Accept
 * either persisted mirror, never infer authority from the copy number.
 * The caller must still prove sole ownership of the entire volume. */
static uint32_t dir_growth_target(struct fat_volume *v, uint32_t dir, uint32_t tail, uint32_t a, uint32_t b) {
    uint32_t target=valid(v,a) ? a : b;
    if (!valid(v,target) || target==tail || target==dir || split12(v,tail) ||
        (a!=b && !((eoc(v,a) && b==target) || (eoc(v,b) && a==target)))) return 0;
    return target;
}
static bool dir_growth_header(struct fat_volume *v, uint32_t dir, uint32_t tail,
                              uint32_t a, uint32_t b, uint32_t target, const uint8_t record[512]) {
    if (memcmp(record+32,"CDGROW1",8)) return 0;
    uint32_t old=fs_rd32(record+68);
    if (!eoc(v,old) || (a!=target && a!=old) || (b!=target && b!=old)) return 0;
    uint8_t expected[512];
    dir_growth_record(v,dir,tail,target,old,expected);
    return !memcmp(record,expected,512);
}
static int dir_growth_intent(struct fat_volume *v, uint32_t dir, uint32_t tail,
                             uint32_t a, uint32_t b, uint32_t *next) {
    uint32_t target=dir_growth_target(v,dir,tail,a,b), first=target;
    if (!target) return 0;
    uint8_t record[512];
    /* One accepted batch may extend the same directory more than once.
     * Every successor must have its own exact empty prepare record; a
     * different live link alone is never authority. The ownership census
     * still proves all of these clusters in every bitmap window. */
    for (uint32_t steps=0;steps<v->clusters;steps++) {
        fs_service();
        int e=readsec(v,cluster_sector(v,target),record); if (e) return e;
        if (!dir_growth_header(v,dir,tail,a,b,target,record)) return 0;
        for (unsigned s=1;s<v->spc;s++) {
            if ((e=readsec(v,cluster_sector(v,target)+s,record))) return e;
            for (unsigned i=0;i<512;i++) if (record[i]) return 0;
        }
        if ((e=get_copy(v,0,target,&a))) return e;
        b=a; if (v->fats==2 && (e=get_copy(v,1,target,&b))) return e;
        if (a==mask(v) && b==mask(v)) { *next=first; return 1; }
        tail=target; target=dir_growth_target(v,dir,tail,a,b);
        if (!target) return 0;
    }
    return 0;
}
static int finish_directory_growth(struct fat_volume *v, uint32_t tail, uint32_t next) {
    int e=publication_stage(v,FAT_P_LINK);
    if (!e) e=set_cluster(v,tail,next);
    if (!e) e=barrier(v);
    if (e) return e;
    /* Re-publish even an already accepted link before erasing the intent:
     * a previous transaction may have lost its durability wait to a retryable
     * cancellation. This transaction must own a real barrier of its own. */
    uint8_t zero[512]={0};
    if ((e=publication_stage(v,v->write_behind ? FAT_P_NAMES : FAT_P_DATA))) return e;
    v->directory_fill=true; e=writesec(v,cluster_sector(v,next),zero); v->directory_fill=false;
    if (e) return e;
    return barrier(v);
}
/* A live caller may retry after a timeout without remounting. Do not let
 * slots erase the remaining intent while the preceding link still owes a
 * flush. The old mount proof and serialized writer turn retain ownership. */
static int settle_directory_growth(struct fat_volume *v, uint32_t dir, uint32_t index) {
    uint32_t sector;int e=dir_sector(v,dir,index,&sector);if (e) return e;
    if (sector<v->data_sector) return 0; /* FAT12/16 fixed root */
    uint8_t record[512];if ((e=readsec(v,sector,record))) return e;
    if (memcmp(record+32,"CDGROW1",8)) return 0;
    uint32_t tail=fs_rd32(record+60),next,a,b;
    if (!valid(v,tail)) return 0;
    if ((e=get_copy(v,0,tail,&a))) return e;
    b=a;if (v->fats==2 && (e=get_copy(v,1,tail,&b))) return e;
    e=dir_growth_intent(v,dir ? dir : v->root,tail,a,b,&next);
    if (e<=0) return e;
    if (cluster_sector(v,next)!=sector) return 0;
    return finish_directory_growth(v,tail,next);
}
static int grow_directory(struct fat_volume *v, uint32_t dir) {
    if (!dir && v->type!=32) return -FS_ENOSPC;
    uint32_t c=dir ? dir : v->root;
    for (uint32_t i=0;i<v->clusters;i++) {
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return e;
        if (eoc(v,n)) {
            /* There is no atomic two-sector update of a live FAT12 link.
             * New directories avoid such clusters. Imported split tails need
             * a future directory COW/recovery design, not an unsafe update. */
            if (split12(v,c)) return -FS_EOPNOTSUPP;
            uint32_t newc; if ((e=allocate(v,1,true,&newc))) return e;
            if ((e=zero_chain(v,newc))) return e;
            uint8_t record[512];
            dir_growth_record(v,dir ? dir : v->root,c,newc,n,record);
            if (v->write_behind && (e=publication_stage(v,FAT_P_PREPARE))) return e;
            if ((e=writesec(v,cluster_sector(v,newc),record)) || (e=barrier(v))) return e;
            /* Both live links are stable before slots()/publish() may put
             * an LFN or alias in this cluster, including a spanning LFN. */
            return finish_directory_growth(v,c,newc);
        }
        if (!valid(v,n)) return corrupt(v,"chain_link",n); c=n;
    }
    return corrupt(v,"chain_cycle",c);
}
/* fx-instwin32: the search reads the directory through one walk (a FAT
 * decode per cluster and a sector read per 16 slots, as a lookup does)
 * instead of a chain walk from the first cluster and a sector read for
 * every slot: creating or renaming a file in Python 2.2's Doc\lib (1,900
 * slots in 15 clusters) decoded 13,000 links and read 1,900 sectors to find
 * its free slots. The walk only reads; whatever grows or settles the
 * directory under it drops its buffered sector first. */
static int slots(struct fat_volume *v, uint32_t dir, unsigned need, uint32_t *start) {
    uint32_t run=0, first_zero=0; bool end=false;
    uint64_t limit=dir || v->type==32 ? (uint64_t)v->clusters*v->spc*16 : v->root_entries;
    if (limit>UINT32_MAX) limit=UINT32_MAX;
    struct dir_walk w; walk_begin(&w,v,dir,0);
    for (uint32_t i=0;(uint64_t)i<limit;i++) {
        uint8_t b[32]; int e=walk_read(v,&w,dir,i,b);
        if (e==-FS_ENOENT) { w.buffered=false; if ((e=grow_directory(v,dir))) return e; if ((e=walk_read(v,&w,dir,i,b))) return e; }
        else if (e) return e;
        if (!b[0] && !(i%((uint32_t)v->spc*16))) { w.buffered=false; if ((e=settle_directory_growth(v,dir,i))) return e; }
        if (!b[0] && !end) { end=true; first_zero=i; }
        if (end || b[0]==0xe5) {
            if (!run) *start=i;
            if (++run==need) {
                if (end) {
                    /* Bytes after the first 00 entry are unspecified on a
                     * foreign volume. Clear every newly exposed slot and a
                     * new terminator DURABLY while the old terminator still
                     * hides them. Otherwise a crash can expose stale owners. */
                    if ((e=publication_stage(v,FAT_P_INIT))) return e;
                    uint8_t zero[32]; memset(zero,0,sizeof(zero));
                    for (uint32_t j=first_zero+1;j<=i;j++)
                        if ((e=dir_write(v,dir,j,zero))) return e;
                    uint32_t sector;
                    e=dir_sector(v,dir,i+1,&sector);
                    if (!e) { if ((e=dir_write(v,dir,i+1,zero))) return e; }
                    else if (e!=-FS_ENOENT) return e;
                    if ((e=barrier(v))) return e;
                }
                return 0;
            }
        } else run=0;
    }
    return -FS_ENOSPC;
}
static bool short_ok(uint16_t c) {
    if (c<=32 || c==127 || c=='.' || c=='"' || c=='*' || c=='+' || c==',' || c=='/' || c==':' || c==';' || c=='<' || c=='=' || c=='>' || c=='?' || c=='[' || c=='\\' || c==']' || c=='|') return false;
    return true;
}
/* fx-instwin32: the numeric tail of an alias (Microsoft FAT specification
 * 1.03, "The Numeric-Tail Generation Algorithm": "~n" with n from 1 to
 * 999999 behind the basis, which gives up a character for every digit that
 * no longer fits in eight; Windows 98 Resource Kit, chapter 10, "Long File
 * Name Support in Windows 98": "If the alias name already exists, the
 * algorithm will generate a unique value for n"). The name chosen is the
 * same as before, the preferred tail when it is free and else the lowest
 * free one, but the directory is read once for a whole window of tails
 * instead of once for each candidate: the installer that renames its k-th
 * module-*.html no longer scans the folder k times (acc-installer-wise32:
 * 33,282 scans for 2,182 files, up to a second in one MoveFile). */
static void alias_tail(const uint8_t basis[11], unsigned b, unsigned tail, uint8_t alias[11]) {
    char digits[6]; unsigned k=0,t=tail; do { digits[k++]=(char)('0'+t%10); t/=10; } while (t);
    memcpy(alias,basis,11); unsigned keep=b; if (keep>7-k) keep=7-k;
    memset(alias+keep,' ',8-keep); alias[keep++]='~';
    while (k) alias[keep++]=(uint8_t)digits[--k];
}
static int alias_text(const uint8_t alias[11], char text[40]) {
    uint8_t b[13]; memcpy(b,alias,11); b[11]=b[12]=0; return alias_decode(b,text);
}
struct alias_search {
    const uint8_t *basis; unsigned b; /* the basis and the length of its name part */
    const char *plain;                /* the basis without a tail; null after the first pass */
    unsigned hint, low;               /* preferred tail (0: none); first tail of the window */
    bool plain_used, hint_used;
    bool strict;                      /* fx-fatrace: the names policy of the walk */
};
/* Every "~digits" that ends the name part of text is a tail the rule may
 * have formed. It counts when the candidate of that tail is this name, by
 * the comparison a candidate was always tested with; a "~1" inside the basis
 * or behind another basis therefore never does. */
static void alias_mark(struct fat_volume *v, struct alias_search *s, const char *text) {
    for (const char *p=text;*p;p++) {
        if (*p!='~' || p[1]<'1' || p[1]>'9') continue;
        unsigned tail=0,k=1;
        while (k<8 && p[k]>='0' && p[k]<='9') tail=tail*10+(unsigned)(p[k++]-'0');
        if (k>7 || (p[k] && p[k]!='.')) continue;
        bool window=tail>=s->low && tail-s->low<FAT_ALIAS_WINDOW;
        if (!window && tail!=s->hint) continue;
        uint8_t alias[11]; char candidate[40];
        alias_tail(s->basis,s->b,tail,alias);
        if (alias_text(alias,candidate) || !path_equal(candidate,text)) continue;
        if (tail==s->hint) s->hint_used=true;
        if (window) v->alias_tails[(tail-s->low)/8]|=(uint8_t)(1u<<((tail-s->low)%8));
    }
}
static __attribute__((noinline)) int alias_pass(struct fat_volume *v, uint32_t dir, const struct fat_entry *ignore,
                                               const struct fat_entry *replacement, struct alias_search *s) {
    struct fat_entry *entry=&v->alias_scratch; uint32_t i=0, settled; int e;
    struct dir_walk w; walk_begin(&w,v,dir,0); w.strict=s->strict;
    memset(v->alias_tails,0,sizeof(v->alias_tails));
    while (!(e=next_entry(v,dir,&i,entry,false,&w,&settled))) {
        if (ignore && entry->index==ignore->index && dir==ignore->parent) continue;
        if (replacement && entry->index==replacement->index && dir==replacement->parent) continue;
        if (s->plain && (path_equal(s->plain,entry->alias) || path_equal(s->plain,entry->name))) s->plain_used=true;
        alias_mark(v,s,entry->alias);
        if (strncmp(entry->name,entry->alias,sizeof(entry->alias))) alias_mark(v,s,entry->name);
    }
    return e==-FS_ENOENT ? 0 : e;
}
int fat_alias_basis_oem(const uint16_t *u,unsigned n,uint8_t basis[11],unsigned page) {
    memset(basis,' ',11); unsigned begin=0,end=n;
    while (begin<n && (u[begin]==' ' || u[begin]=='.')) begin++;
    while (end>begin && (u[end-1]==' ' || u[end-1]=='.')) end--;
    unsigned last=end;
    for (unsigned i=begin;i<end;i++) if (u[i]=='.') last=i;
    bool lossy=begin!=0 || end!=n; unsigned b=0,x=0;
    for (unsigned i=begin;i<end;i++) {
        /* Win98 removes extra periods and continues the primary part;
         * FAT 1.03's first-period sample is NT-modeled. See fx-isoalias. */
        if (u[i]=='.') { if (i!=last) lossy=true; continue; }
        if (u[i]==' ') { lossy=true; continue; }
        uint16_t upper=path_upper(u[i]); int cp=path_oem(upper,page);
        /* A case counterpart absent in the page retains the representable glyph. */
        if (cp<0) cp=path_oem(u[i],page);
        /* CP850 sessions can create e.g. uppercase A-grave, absent from
         * the disk's CP437 aliases. Preserve it in the Unicode LFN and use
         * the FAT specification's lossy basis plus a collision-checked tail.
         * Names beyond the supported OEM repertoire retain their error. */
        if (cp<0 && page==437 && path_oem(u[i],850)>=0) { cp='_'; lossy=true; }
        if (cp<0) return cp;
        if (!short_ok(upper)) { cp='_'; lossy=true; }
        if (i<last) { if (b<8) basis[b++]=(uint8_t)cp; else lossy=true; }
        else { if (x<3) basis[8+x++]=(uint8_t)cp; else lossy=true; }
    }
    if (!b) { basis[0]='_'; b=1; lossy=true; }
    if (basis[0]==0xe5) basis[0]=5;
    return lossy ? 1 : 0;
}
int fat_alias_basis(const uint16_t *u,unsigned n,uint8_t basis[11]) {
    return fat_alias_basis_oem(u,n,basis,437);
}
int fat_alias_hint(const char *name,const char *alias,unsigned *hint) {
    uint16_t units[256]; unsigned n; uint8_t basis[11],short_basis[11],candidate[11];
    *hint=0;
    int e=path_validate_name(name,units,&n); if (e) return e;
    int lossy=fat_alias_basis(units,n,basis); if (lossy<0) return lossy;
    e=path_to_ucs2(alias,units,13,&n); if (e) return e;
    /* A legal SFN round-trips without removal, replacement or truncation. */
    e=fat_alias_basis(units,n,short_basis); if (e) return e<0 ? e : -FS_EINVAL;
    if (!lossy && !memcmp(basis,short_basis,11)) return 0;
    unsigned b=8,end=8; while (b && basis[b-1]==' ') b--;
    while (end && short_basis[end-1]==' ') end--;
    unsigned tilde=end; while (tilde && short_basis[tilde-1]!='~') tilde--;
    if (!tilde || tilde==end || short_basis[tilde]<'1' || short_basis[tilde]>'9') return -FS_EINVAL;
    unsigned tail=0;
    for (unsigned i=tilde;i<end;i++) {
        if (short_basis[i]<'0' || short_basis[i]>'9') return -FS_EINVAL;
        tail=tail*10+(unsigned)(short_basis[i]-'0');
    }
    if (tail>999999) return -FS_EINVAL;
    alias_tail(basis,b,tail,candidate);
    if (memcmp(candidate,short_basis,11)) return -FS_EINVAL;
    *hint=tail; return 0;
}
int fat_verify_alias(struct fat_volume *v,const struct fat_entry *entry) {
    unsigned hint; int e=fat_alias_hint(entry->name,entry->alias,&hint); if (e) return e;
    struct fat_entry other; uint32_t cursor=0; bool found=false;
    while (!(e=fat_next(v,entry->parent,&cursor,&other))) {
        if (!path_equal(other.alias,entry->alias) && !path_equal(other.name,entry->alias)) continue;
        if (found || other.index!=entry->index || other.first!=entry->first ||
            !path_equal(other.name,entry->name) || !path_equal(other.alias,entry->alias)) return -FS_EIO;
        found=true;
    }
    return e!=-FS_ENOENT ? e : found ? 0 : -FS_EIO;
}
static int make_alias_policy(struct fat_volume *v, uint32_t dir, const uint16_t *u, unsigned n, uint8_t alias[11],
                             const struct fat_entry *ignore, const struct fat_entry *replacement, unsigned hint, bool strict) {
    uint8_t basis[11]; int lossy=fat_alias_basis(u,n,basis); if (lossy<0) return lossy;
    unsigned b=8; while (b && basis[b-1]==' ') b--;
    char plain[40]; int e=alias_text(basis,plain); if (e) return e;
    struct alias_search s={.basis=basis,.b=b,.plain=plain,.hint=hint<=999999 ? hint : 0,.low=1,.strict=strict};
    for (;s.low<=999999;s.low+=FAT_ALIAS_WINDOW) {
        if ((e=alias_pass(v,dir,ignore,replacement,&s))) return e;
        if (s.plain) {
            /* The first pass also settles the basis itself and the preferred tail. */
            if (!lossy && !s.plain_used) { memcpy(alias,basis,11); return 0; }
            if (s.hint && !s.hint_used) { alias_tail(basis,b,s.hint,alias); return 0; }
            s.plain=0; s.hint=0;
        }
        for (unsigned k=0;k<FAT_ALIAS_WINDOW && s.low+k<=999999;k++)
            if (!(v->alias_tails[k/8]&(1u<<(k%8)))) { alias_tail(basis,b,s.low+k,alias); return 0; }
    }
    return -FS_ENOSPC;
}
static int make_alias(struct fat_volume *v, uint32_t dir, const uint16_t *u, unsigned n, uint8_t alias[11],
                      const struct fat_entry *ignore, const struct fat_entry *replacement, unsigned hint) {
    return make_alias_policy(v,dir,u,n,alias,ignore,replacement,hint,v->strict_names);
}
/* Win98/Win95 creation (Linux vfat shortname=mixed): only an exact ASCII
 * uppercase short spelling omits the LFN. Preserve all others without NT bits.
 * Count before slot reservation so the transaction journals the same layout. */
static uint8_t name_lfn_count(const char *name, const uint16_t *u, unsigned n, const uint8_t alias[11]) {
    /* Linux to_shortname_char clears its uppercase flag for every OEM byte
     * >= 0x7f before uppercasing, including uppercase and nonletter glyphs. */
    for (unsigned i=0;i<n;i++)
        if (path_cp437(u[i])>=0x7f || path_upper(u[i])!=u[i])
            return (uint8_t)((n+12)/13);
    char short_name[40];
    if (!alias_text(alias,short_name) && !strncmp(short_name,name,sizeof(short_name))) return 0;
    return (uint8_t)((n+12)/13);
}
static int publish_names(struct fat_volume *v, struct fat_entry *e, const uint16_t *u, unsigned n, const uint8_t alias[11]) {
    int stage_error=publication_stage(v,FAT_P_NAMES); if (stage_error) return stage_error;
    /* LFN entries own no clusters. Make them durable before the sole owning
     * short entry, including when entries span multiple sectors. */
    uint8_t b[32]; uint8_t sum=checksum(alias);
    for (unsigned j=0;j<e->lfn_count;j++) {
        unsigned ord=e->lfn_count-j; memset(b,0,sizeof(b)); b[0]=(uint8_t)(ord|(j==0 ? 64 : 0)); b[11]=15; b[13]=sum;
        for (unsigned k=0;k<13;k++) { unsigned pos=(ord-1)*13+k; fs_wr16(b+lfn_offsets[k],pos<n ? u[pos] : pos==n ? 0 : 0xffff); }
        int err=dir_write(v,e->parent,e->lfn_index+j,b); if (err) return err;
    }
    int err=barrier(v); if (err) return err;
    if ((err=publication_stage(v,FAT_P_DIRECTORY))) return err;
    memset(b,0,sizeof(b)); memcpy(b,alias,11); encode_entry(v,b,e);
    if (v->transaction) {
        alias_decode(b,e->alias); path_from_ucs2(u,n,e->name,sizeof(e->name));
        v->transaction->meta->visible=*e; v->transaction->visible_pending=true;
    }
    if ((err=dir_write(v,e->parent,e->index,b))) return err;
    if ((err=barrier(v))) return err;
    alias_decode(b,e->alias); path_from_ucs2(u,n,e->name,sizeof(e->name)); return 0;
}
static int unlink_entry(struct fat_volume *v, const struct fat_entry *e) {
    int stage_error=publication_stage(v,FAT_P_DELETE); if (stage_error) return stage_error;
    uint8_t b[32]; int err=dir_read(v,e->parent,e->index,b); if (err) return err;
    if (v->transaction) {
        v->transaction->meta->unlink_entry=*e; v->transaction->unlink_pending=true;
        v->transaction->unlink_replacement=e==&v->transaction->meta->replacement;
    }
    b[0]=0xe5; if ((err=dir_write(v,e->parent,e->index,b)) || (err=barrier(v))) return err;
    identity_changed(v,e,0,FAT_ID_UNLINK);
    for (unsigned i=0;i<e->lfn_count;i++) {
        if ((err=dir_read(v,e->parent,e->lfn_index+i,b))) return err;
        b[0]=0xe5; if ((err=dir_write(v,e->parent,e->lfn_index+i,b))) return err;
    }
    return barrier(v);
}
int fat_create_hint(struct fat_volume *v, uint32_t dir, const char *name, uint8_t attr, unsigned hint, struct fat_entry *out) {
    context(v,name);
    uint16_t u[256]; unsigned n;
    /* fx-redsd D2 (lead decision 2026-11-23): on a read-only or
     * write-protected volume an existing name is reported first, as NT
     * FASTFAT (FatCommonCreate: a found dirent goes to the open-existing
     * path; the write-protect test is on the not-found path) and Linux
     * (filename_create: EEXIST before EROFS): CreateDirectory gives
     * ERROR_ALREADY_EXISTS, DOS MKDIR error 5 without INT 24h, and the
     * volume is not marked write-protected by a request that writes
     * nothing. A writable volume keeps the order below. */
    if (v->mounted && (v->readonly || !v->dev->write) && !v->layout_recovery && !v->layout_probe_pending &&
        !(attr&~0x37u) && !path_validate_name(name,u,&n) && !fat_lookup(v,dir,name,out)) return -FS_EEXIST;
    int e=writable(v); if (e) return e;
    if (attr&~0x37u) return -FS_EINVAL;
    if ((e=path_validate_name(name,u,&n))) return e;
    e=fat_lookup(v,dir,name,out); if (!e) return -FS_EEXIST; if (e!=-FS_ENOENT) return e;
    uint8_t alias[11]; if ((e=make_alias(v,dir,u,n,alias,0,0,hint))) return e;
    memset(out,0,sizeof(*out)); out->parent=dir; out->attr=attr; out->chain_generation=chain_stamp(v);
    out->lfn_count=name_lfn_count(name,u,n,alias);
    if ((e=slots(v,dir,out->lfn_count+1,&out->lfn_index))) return e;
    out->index=out->lfn_index+out->lfn_count;
    fs_timestamp(&out->times.create_date,&out->times.create_time,&out->times.create_tenths);
    out->times.write_date=out->times.access_date=out->times.create_date;
    out->times.write_time=out->times.create_time;
    if (attr&FAT_ATTR_DIR) {
        if ((e=allocate(v,1,true,&out->first)) || (e=zero_chain(v,out->first))) return e;
        uint8_t b[32]; struct fat_entry dot=*out; dot.size=0;
        memset(b,0,sizeof(b)); memset(b,' ',11); b[0]='.'; encode_entry(v,b,&dot);
        if ((e=dir_write(v,out->first,0,b))) return e;
        b[1]='.'; dot.first=(dir==v->root || !dir) ? 0 : dir; encode_entry(v,b,&dot);
        if ((e=dir_write(v,out->first,1,b)) || (e=barrier(v))) return e;
    }
    if ((e=publish_names(v,out,u,n,alias))) return e;
    identity_changed(v,out,0,FAT_ID_CREATE); /* fx-gap61 w32r3: directory watches */
    return hints(v);
}
int fat_create(struct fat_volume *v,uint32_t dir,const char *name,uint8_t attr,struct fat_entry *out) {
    return fat_create_hint(v,dir,name,attr,0,out);
}
static int read_span(struct fat_volume *v, const struct fat_entry *file, struct fat_cursor *cursor,
                     uint64_t pos, void *buf, size_t size, size_t *done,
                     struct cache_stream *stream, uint32_t *window) {
    context(v,file->name);
    *done=0; if (!buf && size) return -FS_EINVAL;
    if (file->attr&FAT_ATTR_DIR) return -FS_EISDIR;
    if (pos>=file->size || !size) return 0;
    if (size>file->size-pos) size=(size_t)(file->size-pos);
    uint32_t c; uint32_t cluster_bytes=(uint32_t)v->spc*512;
    uint32_t index=(uint32_t)pos/cluster_bytes;
    int e=read_cluster(v,file,cursor,index,&c); if (e) return e;
    unsigned off=(uint32_t)pos%cluster_bytes; uint32_t walked=0;
    while (size) {
        /* The private cached reader discards the relay on any miss. Bound
         * each cache hold and never infer adjacency across a cluster edge.
         * Redo/transaction overlays must still be checked by readsec. */
        if (v->cache_only && !v->transaction && !v->defrag_redo_count && size<=CACHE_PEEK_BYTES) {
            uint64_t sector=cluster_sector(v,c)+off/512;
            unsigned n=cluster_bytes-off, miss=0; if (n>size) n=(unsigned)size;
            if ((e=fs_request_check())) return e;
            if (sector>=v->sectors || (off%512+n+511)/512>v->sectors-sector)
                return corrupt(v,"read_bounds",c);
            e=cache_peek_fat(v->cache,v->dev,v->start+sector,pos+*done,(uint8_t *)buf+*done,n,&miss,stream,window);
            if (e) {
                if (v->cache_miss==UINT64_MAX) v->cache_miss=sector+miss;
                return e;
            }
            *done+=n; size-=n; off+=n;
        } else if (off%512 || size<512 || v->cache_only) {
            uint8_t b[512]; if ((e=readsec(v,cluster_sector(v,c)+off/512,b))) return e;
            size_t n=512-off%512; if (n>size) n=size;
            memcpy((uint8_t *)buf+*done,b+off%512,n); *done+=n; size-=n; off+=(unsigned)n;
        } else {
            uint64_t sector=cluster_sector(v,c)+off/512;
            unsigned limit=(unsigned)(size/512);
            if (limit>BLKDEV_READ_SECTORS) limit=BLKDEV_READ_SECTORS;
            unsigned n=0;
            /* Only adjacent cluster numbers are physically contiguous. Do
             * not read a fragmented successor or bytes beyond the EOF. */
            while (n<limit) {
                unsigned take=(cluster_bytes-off)/512;
                if (take>limit-n) take=limit-n;
                n+=take; off+=take*512;
                if (n==limit) break;
                uint32_t next;
                if ((e=read_next_cluster(v,file,cursor,index,c,&next))) return e;
                if (!valid(v,next) || walked+1>=v->clusters) return corrupt(v,"read_chain",next);
                if (next!=c+1) break;
                walked++; index++; c=next; off=0;
            }
            if (file_read_cancelled && file_read_cancelled()) return -4;
            if (sector>=v->sectors || n>v->sectors-sector) return corrupt(v,"read_bounds",c);
            e=v->dev->logical ? logical_device(v,BLK_READ,v->start+sector,n,(uint8_t *)buf+*done) :
                cache_read_run(v->cache,v->dev,v->start+sector,n,(uint8_t *)buf+*done);
            if (e) {
                if (e==-FS_EQUARANTINED || v->dev->quarantined) {
                    v->ro_reasons|=FAT_RO_WRITE_ERROR;
                    fat_revoke_write(v,"device_quarantined",c);
                }
                return e==-FS_EQUARANTINED ? -FS_EIO : e;
            }
            *done+=n*512; size-=n*512;
        }
        if (off==cluster_bytes && size) {
            uint32_t next; if ((e=read_next_cluster(v,file,cursor,index,c,&next))) return e;
            if (!valid(v,next) || ++walked>=v->clusters) return corrupt(v,"read_chain",next);
            index++; c=next; off=0;
        }
    }
    cursor_set(cursor,file,index,c); /* the cluster holding the last byte read */
    return 0;
}
int fat_read_cursor(struct fat_volume *v, const struct fat_entry *file, struct fat_cursor *cursor,
                    uint64_t pos, void *buf, size_t size, size_t *done) {
    int e=read_span(v,file,cursor,pos,buf,size,done,0,0);
    if (e && cursor) *cursor=(struct fat_cursor){0}; /* cancellation, I/O or corruption */
    return e;
}
int fat_read(struct fat_volume *v, const struct fat_entry *file, uint64_t pos, void *buf, size_t size, size_t *done) {
    return fat_read_cursor(v,file,0,pos,buf,size,done);
}
/* Plan only one contiguous run, bounded by file EOF, FAT links, volume and
 * generation. Metadata lookups retain readsec's bounded existing read-ahead;
 * data is queued, never read speculatively in the demand caller. */
int fat_read_stream(struct fat_volume *v, const struct fat_entry *file, uint64_t pos,
                    void *buf, size_t size, size_t *done, struct cache_stream *stream,
                    struct fat_cursor *cursor) {
    /* fx-23: background (idle-class) readers never queue read-ahead; it
     * would run on the P_DEVICE storage writer on their behalf. */
    const struct vfs_request *request=fs_request_current();
    if (!v->cache->adaptive || v->dev->logical || (request && request->background))
        return fat_read_cursor(v,file,cursor,pos,buf,size,done);
    /* One settled cluster can account the entire demand and train the
     * stream inside the same cache hold as its data. Cross-cluster and
     * blocking transfers keep the full begin/end interval. */
    uint32_t window=0, cluster_bytes=(uint32_t)v->spc*512u;
    int e;
    if (v->cache_only && !v->transaction && !v->defrag_redo_count && size && size<=CACHE_PEEK_BYTES &&
        pos<file->size && cluster_bytes && size<=cluster_bytes-(uint32_t)pos%cluster_bytes) {
        e=read_span(v,file,cursor,pos,buf,size,done,stream,&window);
        if (e && cursor) *cursor=(struct fat_cursor){0};
    } else if (v->cache_only) {
        /* A speculative namespace probe is not a failed demand. Train
         * only a completed read. A miss goes through the full path once. */
        e=fat_read_cursor(v,file,cursor,pos,buf,size,done);
        if (!e) {
            cache_stream_begin(v->cache,stream,v->dev,pos);
            window=cache_stream_end(stream,pos,*done,true);
        }
    } else {
        cache_stream_begin(v->cache,stream,v->dev,pos);
        e=fat_read_cursor(v,file,cursor,pos,buf,size,done);
        window=cache_stream_end(stream,pos,*done,!e);
    }
    uint64_t end=pos+*done;
    if (e || !window || end>=file->size || fs_request_check()) return e;
    /* A partially read sector was already demanded. Prefetch only complete
     * sectors, including no bytes beyond the logical EOF. */
    uint64_t first=(end+511)&~(uint64_t)511;
    if (first>=file->size || file->size-first<512) return e;
    uint32_t cb=(uint32_t)v->spc*512, c;
    /* The demand read left the cursor on its last cluster: zero or one link. */
    uint32_t index=(uint32_t)(first/cb);
    if (read_cluster(v,file,cursor,index,&c)) return e;
    uint32_t off=(uint32_t)(first%cb), count=0, walked=0;
    uint32_t limit=(uint32_t)((file->size-first)/512);
    if (limit>window/512) limit=window/512;
    uint64_t sector=cluster_sector(v,c)+off/512;
    while (count<limit) {
        uint32_t n=(cb-off)/512; if (n>limit-count) n=limit-count;
        count+=n; off+=n*512;
        if (count==limit) break;
        uint32_t next;
        if (read_next_cluster(v,file,cursor,index,c,&next) || !valid(v,next) || ++walked>=v->clusters || next!=c+1) break;
        c=next; index++; off=0;
    }
    if (sector<v->sectors && count<=v->sectors-sector)
        cache_stream_queue(stream,v->start+sector,count);
    return e;
}
/* Full-file COW gives one atomic owning-entry switch, including FAT12 packed
 * entries and shrinking. No private data cache, buffers or heap allocation. */
static int replace(struct fat_volume *v, struct fat_entry *file, uint32_t size, uint64_t pos, const void *data, size_t amount, int attr) {
    uint32_t cb=(uint32_t)v->spc*512, count=size/cb+(size%cb!=0), first=0;
    int e=allocate(v,count,false,&first); if (e) return e;
    if ((e=publication_stage(v,FAT_P_DATA))) return e;
    uint32_t c=first, oldc=file->first; uint64_t at=0;
    for (uint32_t i=0;i<count;i++) {
        for (unsigned s=0;s<v->spc;s++,at+=512) {
            uint8_t b[512]; memset(b,0,sizeof(b));
            if (at<size && at<file->size) {
                if (!valid(v,oldc)) { e=corrupt(v,"replace_chain",oldc); goto abandon; }
                if ((e=readsec(v,cluster_sector(v,oldc)+s,b))) goto abandon;
                uint64_t keep=file->size<size ? file->size : size;
                if (at+512>keep) memset(b+(size_t)(keep-at),0,(size_t)(at+512-keep));
            }
            uint64_t lo=at>pos ? at : pos, hi=at+512<pos+amount ? at+512 : pos+amount;
            if (lo<hi) memcpy(b+(size_t)(lo-at),(const uint8_t *)data+(size_t)(lo-pos),(size_t)(hi-lo));
            if ((e=writesec(v,cluster_sector(v,c)+s,b))) return e;
        }
        if (i+1<count) {
            uint32_t next;
            if ((e=fat_get_cluster(v,c,&next))) goto abandon;
            if (!valid(v,next)) { e=corrupt(v,"replace_destination",next); goto abandon; } c=next;
            if (at<file->size) {
                if ((e=fat_get_cluster(v,oldc,&next))) goto abandon;
                if (!valid(v,next)) { e=corrupt(v,"replace_source",next); goto abandon; } oldc=next;
            }
        }
    }
    if ((e=barrier(v))) return e;
    struct fat_entry changed=*file; changed.first=first; changed.size=size;
    if (attr>=0) changed.attr=(uint8_t)attr;
    changed.attr|=FAT_ATTR_ARCHIVE;
    /* f3-51c: relocation; every cursor of the former chain is now foreign. */
    changed.chain_generation=chain_stamp(v); changed.write_cursor=(struct fat_write_cursor){0};
    uint8_t tenths; fs_timestamp(&changed.times.write_date,&changed.times.write_time,&tenths);
    if ((e=update(v,&changed))) return e;
    uint32_t old=file->first; *file=changed;
    if ((e=release_chain(v,old))) return e;
    return hints(v);
abandon:
    /* I/O failures revoke writing; no speculative cleanup after an error. */
    return write_error(v,e);
}
/* Select without reserving: the caller holds the namespace lock through all
 * passes. Thus data can be durable BEFORE any new allocation is published.
 * Avoid FAT12 links whose later live extension would require two sectors.
 * fx-fatscan: entries are decoded from the held FAT sector (link_next), one
 * fetch per 128 FAT32 entries; a claim may wait for other writers, so the
 * held copy is dropped after each one. */
static int write_free(struct fat_volume *v, struct fat_link_reader *r, uint32_t *cursor, uint32_t *scanned, uint32_t *out) {
    bool drained=false, held_seen=false;
retry:
    while (*scanned<v->clusters) {
        uint32_t c=*cursor;
        if (!valid(v,c)) c=2;
        *cursor=c+1; (*scanned)++;
        uint32_t n; int e=link_next(v,r,c,&n); if (e) return e;
        bool held=!n && !split12(v,c) && reclaim_held(v,c);
        held_seen|=held;
        if (!n && !split12(v,c) && !held) {
            e=transaction_cluster(v,c); r->loaded=UINT64_MAX;
            if (e==-FS_EBUSY) continue;
            if (e) return e;
            *out=c; return 0;
        }
    }
    if (!drained && !v->dev->logical && !v->preparing && (held_seen || cache_pending_frees(v->cache,v->dev,
            v->start+v->reserved+(uint64_t)v->active_fat*v->fat_sectors,v->clusters,v->type))) {
        int e=reclaim_checkpoint(v); if (e) return e;
        drained=true; *scanned=0; *cursor=v->next_free; r->loaded=UINT64_MAX; goto retry;
    }
    return -FS_ENOSPC;
}
static int write_data(struct fat_volume *v, uint32_t c, uint64_t base,
                      uint64_t begin, uint64_t end, uint64_t pos,
                      const void *data, size_t size, bool fresh) {
    for (uint64_t at=begin&~511ull;at<end;at+=512) {
        uint8_t b[512];
        uint64_t lo=begin>at ? begin : at, hi=end<at+512 ? end : at+512;
        int e;
        if (!fresh && (lo!=at || hi!=at+512)) {
            if ((e=readsec(v,cluster_sector(v,c)+(uint32_t)((at-base)/512),b))) return e;
        } else memset(b,0,sizeof(b));
        memset(b+(size_t)(lo-at),0,(size_t)(hi-lo));
        lo=lo>pos ? lo : pos; hi=hi<pos+size ? hi : pos+size;
        if (lo<hi) {
            if (v->transaction && v->transaction->read_data)
                v->transaction->read_data(v->transaction->read_data_ctx,(uint32_t)(lo-pos),b+(size_t)(lo-at),(unsigned)(hi-lo));
            else memcpy(b+(size_t)(lo-at),(const uint8_t *)data+(size_t)(lo-pos),(size_t)(hi-lo));
        }
        if ((e=writesec(v,cluster_sector(v,c)+(uint32_t)((at-base)/512),b))) return e;
    }
    return 0;
}
static int write_span(struct fat_volume *, struct fat_entry *, struct fat_cursor *, uint64_t, const void *, size_t, uint32_t, size_t *, bool, bool);
struct logical_admission { struct fat_volume *volume; unsigned sectors; };
static int admit_call(void *arg) {
    struct logical_admission *a=arg;
    return a->volume->logical_admit(a->volume->logical_commit_ctx,a->sectors);
}
static int logical_admit(struct fat_volume *v,unsigned sectors) {
    if (!v->logical_admit) return 0;
    struct logical_admission a={v,sectors};
    return v->io_window ? v->io_window(v->io_window_ctx,v,false,admit_call,&a) : admit_call(&a);
}
struct logical_hold_call { struct fat_volume *v; unsigned *credit, sectors; };
static int hold_call(void *arg) {
    struct logical_hold_call *a=arg;
    return a->v->logical_hold(a->v->logical_commit_ctx,a->credit,a->sectors);
}
static int logical_hold(struct fat_volume *v,unsigned *credit,unsigned sectors) {
    if (!v->logical_hold) return 0;
    struct logical_hold_call a={v,credit,sectors};
    return sectors>*credit && v->io_window ? v->io_window(v->io_window_ctx,v,false,hold_call,&a) : hold_call(&a);
}
static void logical_retire(struct fat_volume *v,unsigned *credit,unsigned remaining) {
    if (credit && *credit>remaining) (void)logical_hold(v,credit,remaining);
}
/* Reserve the worst-case split FAT12 sectors for every remaining cluster.
 * This walk is read-only; a rejected promise creates no persistent work. */
static int chain_credit(struct fat_volume *v,uint32_t c,unsigned *sectors) {
    for (uint32_t i=0;c && i<v->clusters;i++) {
        if (!valid(v,c)) return corrupt(v,"credit_chain",c);
        *sectors+=v->fats*(v->type==12 && offset(v,c)%512==511 ? 2u : 1u);
        uint32_t next; int e=fat_get_cluster(v,c,&next); if (e) return e;
        if (eoc(v,next)) return 0;
        c=next;
    }
    return c ? corrupt(v,"credit_cycle",c) : 0;
}
/* Both shrink and unlink use this volume-serialized, exactly-once cursor. */
static int reclaim_tail(struct fat_volume *v,struct fat_shrink *s) {
    int e;
    while (s->phase==3 || s->phase==4) {
        if (!s->tail) { s->phase=5; break; }
        unsigned need=v->fats*(v->type==12 && offset(v,s->tail)%512==511 ? 2u : 1u);
        if ((e=logical_admit(v,need))) return e;
        if (s->phase==3) {
            if (!valid(v,s->tail)) return corrupt(v,"shrink_chain",s->tail);
            if ((e=fat_get_cluster(v,s->tail,&s->next))) return e;
            if (eoc(v,s->next)) s->next=0;
            else if (!valid(v,s->next)) return corrupt(v,"shrink_next",s->next);
            s->phase=4;
        }
        if ((e=publication_stage(v,FAT_P_RECLAIM))) return e;
        v->reclaim_shrink=s;
        if ((e=set_cluster(v,s->tail,0))) {
            if (!v->mirror_pending) v->reclaim_shrink=0;
            return e;
        }
        if ((e=barrier(v))) return e;
    }
    if (s->phase==5) {
        if (v->type==32 && v->fsinfo) {
            unsigned remaining=s->credit ? s->credit-1u : 0;
            if ((e=logical_admit(v,1)) || (e=hints_write(v))) return e;
            logical_retire(v,&s->credit,remaining);
        }
        s->phase=8;
    }
    return barrier(v);
}
int fat_write_cursor(struct fat_volume *v, struct fat_entry *file, struct fat_cursor *cursor,
                     uint64_t pos, const void *data, size_t size, size_t *done) {
    context(v,file->name);
    *done=0; int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_DIR) return -FS_EISDIR;
    if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    if (!data && size && !(v->transaction && v->transaction->read_data)) return -FS_EINVAL;
    if (pos>UINT32_MAX || size>UINT32_MAX-pos) return -FS_EFBIG;
    if (!size) return 0;
    if (v->logical_admit) {
        /* Include unaligned DATA, gap initialization, both FAT mirrors
         * (including split FAT12 entries), the old tail, directory/FSInfo.
         * The private writer turn excludes another mutator until retirement. */
        uint32_t cb=(uint32_t)v->spc*512, end=(uint32_t)(pos+size);
        uint32_t first=(uint32_t)(pos<file->size ? pos : file->size);
        unsigned data_sectors=(end-1u)/512u-first/512u+1u;
        unsigned extra=end>file->size ? (end+cb-1ull)/cb-(file->size+cb-1ull)/cb : 0;
        unsigned metadata=1u+(extra ? (extra+1u)*v->fats*2u+(v->type==32 && v->fsinfo ? 1u : 0u) : 0u);
        e=logical_admit(v,data_sectors+metadata);
        if (e) return e;
    }
    e=write_span(v,file,cursor,pos,data,size,(uint32_t)(pos+size),done,true,false);
    if (e && cursor) *cursor=(struct fat_cursor){0};
    return e;
}
int fat_write(struct fat_volume *v, struct fat_entry *file, uint64_t pos, const void *data, size_t size, size_t *done) {
    return fat_write_cursor(v,file,0,pos,data,size,done);
}
static int extend(struct fat_volume *v, struct fat_entry *file, uint32_t size, bool initialize, bool accepted) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_DIR) return -FS_EISDIR;
    if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    if (size<=file->size) return size==file->size ? 0 : -FS_EINVAL;
    if (v->logical_admit) {
        uint32_t cb=(uint32_t)v->spc*512;
        unsigned extra=(size+cb-1ull)/cb-(file->size+cb-1ull)/cb;
        unsigned data=initialize ? (size-1u)/512u-file->size/512u+1u : 0;
        unsigned metadata=1u+(extra ? (extra+1u)*v->fats*2u+(v->type==32 && v->fsinfo ? 1u : 0u) : 0u);
        if ((e=logical_admit(v,data+metadata))) return e;
    }
    size_t done;
    return write_span(v,file,0,file->size,0,0,size,&done,initialize,accepted);
}
int fat_extend(struct fat_volume *v, struct fat_entry *file, uint32_t size) {
    return extend(v,file,size,true,false);
}
/* Metadata-only reservation: the pagefile owner writes slots before reading;
 * DOS preallocation on its private logical disk retains DOS's unchanged
 * sector contents. Ordinary native append/extension initializes its data. */
int fat_reserve(struct fat_volume *v, struct fat_entry *file, uint32_t size) {
    return extend(v,file,size,false,false);
}
/* fx-pagergrow: the same reservation with the chain, link and length
 * accepted by the cache in the ordered write-behind stages an ordinary
 * extension uses (CHAIN, LINK, DIRECTORY), without a durability barrier per
 * step. The pagefile owner makes the whole extent durable once (FAT_TX_COMMIT)
 * before any slot is published or written. */
int fat_reserve_accepted(struct fat_volume *v, struct fat_entry *file, uint32_t size) {
    return extend(v,file,size,false,true);
}
/* fx-q3io: write_span's phases for the Win32 write-cost record: positioning
 * and metadata (META), the free-cluster preflight (SCAN), the data images
 * (DATA); barriers and publications charge their own phases. */
static int write_span_phases(struct fat_volume *v, struct fat_entry *file, struct fat_cursor *cursor,
                      uint64_t pos, const void *data, size_t size, uint32_t end, size_t *done, bool initialize,
                      struct cost_probe *cost) {
    int e;
    identity_changed(v,file,file,FAT_ID_WRITE);
    if (initialize && (e=publication_stage(v,FAT_P_DATA))) return e;
    uint32_t cb=(uint32_t)v->spc*512;
    uint32_t count=file->size/cb+(file->size%cb!=0), tail=0;
    uint32_t need=end/cb+(end%cb!=0), extra=0;
    if (end>file->size) {
        /* Reuse an owned excess tail left by an interrupted size publish. */
        if (file->first) {
            if (!count) count=1;
            if ((e=file_cluster(v,file,cursor,count-1,&tail))) return e;
            for (;;) {
                uint32_t next; if ((e=fat_get_cluster(v,tail,&next))) return e;
                if (eoc(v,next)) break;
                if (!valid(v,next) || count>=v->clusters) return corrupt(v,"write_chain",next);
                count++; tail=next;
            }
        }
        if (need>count) extra=need-count;
    }
    uint32_t available=v->free_clusters>v->capacity_reserved ? v->free_clusters-v->capacity_reserved : 0;
    if (extra>v->free_clusters || (!v->transaction && extra>available)) return -FS_ENOSPC;
    if (extra && tail && split12(v,tail)) return -FS_EOPNOTSUPP;
    /* fx-fatscan: one search per write. The data and chain passes restart at
     * the preflight's first selection, not at the hint (the transaction path
     * reuses its claims); the hint then advances past the last selection. */
    uint32_t start=v->next_free, free_cursor=start, scanned=0, c=0, first_free=0;
    struct fat_link_reader reader={.loaded=UINT64_MAX};
    /* Claims already live in the transaction's page. Reuse them rather
     * than duplicating the journal's potentially large set on the stack. */
    uint32_t *selected=v->transaction ? v->transaction->clusters+v->transaction->allocated : 0;
    if (v->transaction && extra>v->transaction->cluster_limit-v->transaction->allocated) return -FS_ENOSPC;
    /* Preflight ENOSPC, including excluded FAT12 split entries, before data. */
    cost_switch(cost,COST_SCAN);
    for (uint32_t i=0;i<extra;i++) {
        if ((e=write_free(v,&reader,&free_cursor,&scanned,&c))) return e;
        if (!i) first_free=c;
        if (v->transaction) selected[i]=c;
    }
    cost_switch(cost,COST_DATA);
    uint64_t begin=pos<file->size ? pos : file->size;
    uint32_t index=(uint32_t)(begin/cb), last=0, last_index=0;
    if (initialize && index<count) {
        if ((e=file_cluster(v,file,cursor,index,&c))) return e;
        while (index<count && begin<end) {
            uint64_t base=(uint64_t)index*cb, stop=base+cb;
            if (stop>end) stop=end;
            if ((e=write_data(v,c,base,begin,stop,pos,data,size,false))) return e;
            last=c; last_index=index; begin=stop; index++;
            if (index<count && begin<end) {
                uint32_t next; if ((e=fat_get_cluster(v,c,&next))) return e;
                if (!valid(v,next)) return corrupt(v,"write_chain",next);
                c=next;
            }
        }
    }
    free_cursor=first_free; scanned=0; reader.loaded=UINT64_MAX;
    for (uint32_t i=0;initialize && i<extra;i++) {
        if (v->transaction) c=selected[i];
        else if ((e=write_free(v,&reader,&free_cursor,&scanned,&c))) return write_error(v,e);
        uint64_t base=(uint64_t)(count+i)*cb;
        uint64_t stop=base+cb; if (stop>end) stop=end;
        /* Slack beyond EOF is not visible. A later extension initializes it
         * then; do not prewrite a 64 KiB cluster for a 4 KiB append. */
        if ((e=write_data(v,c,base,base,stop,pos,data,size,true))) return e;
        last=c; last_index=count+i;
    }
    if (initialize && (e=barrier(v))) return e; /* data before any allocation links */
    cost_switch(cost,COST_META);
    if ((e=publication_stage(v,FAT_P_CHAIN))) return e;
    uint32_t first=0, previous=0;
    free_cursor=first_free; scanned=0; reader.loaded=UINT64_MAX;
    for (uint32_t i=0;i<extra;i++) {
        if (v->transaction) { c=selected[i]; free_cursor=c+1; }
        else if ((e=write_free(v,&reader,&free_cursor,&scanned,&c))) return write_error(v,e);
        reader.loaded=UINT64_MAX; /* the links below change the held sector */
        if ((e=set_cluster(v,c,mask(v)))) return e;
        if (previous && (e=set_cluster(v,previous,c))) return e;
        if (!first) first=c;
        previous=c;
        if (!initialize) { last=c; last_index=count+i; }
        v->free_clusters--;
    }
    if (extra) {
        hint_advance(v,start,free_cursor);
        if ((e=barrier(v))) return e; /* complete detached chain */
        /* f3-51c: the FAT_P_LINK group mutates this file's chain. Stamp the
         * caller's entry first, so even a failed group retires its cursors. */
        file->chain_generation=chain_stamp(v);
        if (tail && ((e=publication_stage(v,FAT_P_LINK)) || (e=set_cluster(v,tail,first)) || (e=barrier(v)))) return e;
    }
    struct fat_entry changed=*file;
    if (!changed.first) changed.first=first;
    if (end>changed.size) changed.size=end;
    changed.attr|=FAT_ATTR_ARCHIVE;
    changed.write_cursor=(struct fat_write_cursor){0};
    if (last) changed.write_cursor=(struct fat_write_cursor){.generation=changed.chain_generation,
        .first=changed.first,.index=last_index,.cluster=last};
    uint8_t tenths; fs_timestamp(&changed.times.write_date,&changed.times.write_time,&tenths);
    if ((e=update(v,&changed))) return e; /* chain before directory length */
    *file=changed; *done=size;
    if (cursor) {
        if (last) cursor_set(cursor,&changed,last_index,last); /* the last cluster written */
        else *cursor=(struct fat_cursor){0};
    }
    return extra ? hints(v) : 0;
}
static int write_span(struct fat_volume *v, struct fat_entry *file, struct fat_cursor *cursor,
                      uint64_t pos, const void *data, size_t size, uint32_t end, size_t *done, bool initialize,
                      bool accepted) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_META);
    bool saved=v->write_behind;
    v->write_behind=(initialize || accepted) && lazy_allowed(v);
    int e=write_span_phases(v,file,cursor,pos,data,size,end,done,initialize,cost);
    if (v->write_behind) {
        if (!e && v->transaction) e=transaction_publish(v,false);
        bool suspended=v->transaction && transaction_suspend(v->transaction);
        if (!e) e=cache_ordered_tick(v->cache,v->dev);
        if (suspended) transaction_resume(v->transaction);
        if (!e) e=cache_completion(v->cache,v->dev,&v->completion);
    }
    v->write_behind=saved;
    cost_switch(cost,phase); return e;
}
int fat_truncate(struct fat_volume *v, struct fat_entry *file, uint64_t size) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_DIR) return -FS_EISDIR; if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    if (size>UINT32_MAX) return -FS_EFBIG;
    /* A zero-length reserved file may still own its entire crash tail. */
    if (size==file->size && (size || !file->first)) return 0;
    identity_changed(v,file,file,FAT_ID_TRUNCATE);
    return replace(v,file,(uint32_t)size,0,0,0,-1);
}
/* LFN replacement publishes length and attributes in the same owning
 * entry switch. Check the old attributes before installing the new ones. */
int fat_recreate(struct fat_volume *v,struct fat_entry *file,uint8_t attr) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_DIR) return -FS_EISDIR;
    if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    if (attr&~0x27u) return -FS_EINVAL;
    identity_changed(v,file,file,FAT_ID_TRUNCATE);
    return replace(v,file,0,0,0,0,attr);
}
/* VFAT ordering: smaller owning entry, then EOF, then tail reclamation.
 * No retained data is copied and no new cluster is allocated. Each phase
 * keeps its next pointer before any interruptible publication. */
int fat_dos_shrink(struct fat_volume *v,struct fat_entry *file,struct fat_shrink *s,uint32_t size) {
    int e=writable(v); if (e) return e;
    if (!v->dev->logical) return -FS_EOPNOTSUPP;
    if (file->attr&(FAT_ATTR_DIR|FAT_ATTR_RO)) return -FS_EACCES;
    if (s->phase && s->size!=size) return -FS_EBUSY;
    bool fresh=!s->phase;
    if (fresh) {
        if (size>file->size) return -FS_EINVAL;
        if (size==file->size && (size || !file->first)) return 0;
        uint32_t last=0,tail=file->first;
        if (size) {
            if ((e=file_cluster(v,file,0,(size-1)/((uint32_t)v->spc*512),&last)) ||
                (e=fat_get_cluster(v,last,&tail))) return e;
            if (eoc(v,tail)) tail=0;
            else if (!valid(v,tail)) return corrupt(v,"shrink_tail",tail);
        }
        unsigned sectors=1u+(v->type==32 && v->fsinfo ? 1u : 0u);
        if (last && tail) sectors+=v->fats*(v->type==12 && offset(v,last)%512==511 ? 2u : 1u);
        if ((e=chain_credit(v,tail,&sectors))) return e;
        /* Reserve everything before initializing a node-owned obligation. */
        unsigned credit=0;
        if ((e=logical_hold(v,&credit,sectors))) return e;
        *s=(struct fat_shrink){.size=size,.last=last,.tail=tail,.phase=1,.credit=credit};
    }
    unsigned *saved=v->credit; v->credit=&s->credit;
    if (s->phase==1) {
        unsigned remaining=s->credit ? s->credit-1u : 0;
        e=logical_admit(v,1);
        if (e) {
            if (fresh) { (void)logical_hold(v,&s->credit,0); *s=(struct fat_shrink){0}; }
            goto out;
        }
        struct fat_entry changed=*file;
        changed.size=size; if (!size) changed.first=0;
        changed.attr|=FAT_ATTR_ARCHIVE;
        uint8_t tenths; fs_timestamp(&changed.times.write_date,&changed.times.write_time,&tenths);
        uint8_t b[32];
        if (file->index!=UINT32_MAX) {
            if ((e=dir_read(v,file->parent,file->index,b))) goto out;
            encode_entry(v,b,&changed);
            if ((e=dir_write(v,file->parent,file->index,b))) goto out;
        }
        logical_retire(v,&s->credit,remaining);
        identity_changed(v,file,file,FAT_ID_TRUNCATE);
        changed.chain_generation=chain_stamp(v); changed.write_cursor=(struct fat_write_cursor){0};
        *file=changed; s->phase=6; /* publication succeeded, even if barrier fails */
    }
    if (s->phase==6) { if ((e=barrier(v))) goto out; s->phase=2; }
    if (s->phase==2) {
        if (s->last && s->tail) {
            unsigned need=v->fats*(v->type==12 && offset(v,s->last)%512==511 ? 2u : 1u);
            if ((e=logical_admit(v,need))) goto out;
            if ((e=publication_stage(v,FAT_P_LINK))) goto out;
            v->link_shrink=s;
            e=set_cluster(v,s->last,mask(v));
            if (e) { if (!v->mirror_pending) v->link_shrink=0; goto out; }
        } else s->phase=7;
    }
    if (s->phase==7) { if ((e=barrier(v))) goto out; s->phase=3; }
    e=reclaim_tail(v,s);
    if (!e) { (void)logical_hold(v,&s->credit,0); *s=(struct fat_shrink){0}; }
out:
    v->credit=saved; return e;
}
int fat_write_reserved_cursor(struct fat_volume *v, const struct fat_entry *file, struct fat_cursor *cursor, uint32_t capacity,
                       uint64_t pos, const void *data, size_t size, size_t *done) {
    context(v,file->name);
    *done=0; int e=writable(v); if (e) return e;
    if (file->attr&(FAT_ATTR_RO|FAT_ATTR_DIR)) return -FS_EACCES;
    if ((!data && size) || pos>capacity || size>capacity-pos || (pos&511) || (size&511)) return -FS_EINVAL;
    if (!size) return 0;
    identity_changed(v,file,file,FAT_ID_WRITE);
    if ((e=publication_stage(v,FAT_P_DATA))) return e;
    uint32_t cb=(uint32_t)v->spc*512, c;
    uint32_t index=(uint32_t)pos/cb;
    if ((e=file_cluster(v,file,cursor,index,&c))) return e;
    unsigned off=(uint32_t)pos%cb;
    while (*done<size) {
        if ((e=writesec(v,cluster_sector(v,c)+off/512,(const uint8_t *)data+*done))) return e;
        *done+=512; off+=512;
        if (off==cb && *done<size) {
            uint32_t next; if ((e=fat_get_cluster(v,c,&next))) return e;
            if (!valid(v,next)) return corrupt(v,"reserved_chain",next);
            c=next; index++; off=0;
        }
    }
    /* An exclusive append-only journal owns its own data-before-marker
     * barriers. Ordinary reserved log writes retain synchronous durability. */
    e=v->transaction && v->transaction->buffered ? transaction_publish(v,false) : barrier(v);
    if (!e) cursor_set(cursor,file,index,c);
    else if (cursor) *cursor=(struct fat_cursor){0};
    return e;
}
int fat_write_reserved(struct fat_volume *v, const struct fat_entry *file, uint32_t capacity,
                       uint64_t pos, const void *data, size_t size, size_t *done) {
    return fat_write_reserved_cursor(v,file,0,capacity,pos,data,size,done);
}
int fat_publish_reserved(struct fat_volume *v, struct fat_entry *file, bool finish) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if ((e=barrier(v))) return e;
    uint8_t tenths;
    fs_timestamp(&file->times.write_date,&file->times.write_time,&tenths);
    file->attr|=FAT_ATTR_ARCHIVE;
    if (!finish) return update(v,file);
    uint32_t tail=file->first, last=0;
    if (file->size) {
        uint32_t cb=(uint32_t)v->spc*512;
        if ((e=chain_at(v,file->first,(file->size-1)/cb,&last))) return e;
        if ((e=fat_get_cluster(v,last,&tail))) return e;
        if (eoc(v,tail)) tail=0;
        else if (!valid(v,tail)) return corrupt(v,"reserved_tail",tail);
    } else file->first=0;
    /* f3-51c: cutting the reserved tail mutates this file's chain. */
    if (tail) { file->chain_generation=chain_stamp(v); file->write_cursor=(struct fat_write_cursor){0}; }
    /* Publish the smaller length before unlinking the reserved tail. A
     * crash between these barriers leaves owned excess, never a short chain. */
    if ((e=update(v,file))) return e;
    if (last && tail) {
        if ((e=publication_stage(v,FAT_P_LINK)) || (e=set_cluster(v,last,mask(v))) || (e=barrier(v))) return e;
    }
    if (tail && (e=release_chain(v,tail))) return e;
    return tail ? hints(v) : 0;
}
/* A failed unlink no longer has a VFS stack frame. Own both the directory
 * progress and detached chain until unmount or another writer finishes it. */
struct fat_delete { struct fat_entry entry; struct fat_shrink reclaim; unsigned phase, slot; };
_Static_assert(sizeof(struct fat_delete)<=4096,"logical deletion is one owned page");
static int finish_delete(struct fat_volume *v) {
    struct fat_delete *d=v->deletion; if (!d) return 0;
    unsigned *saved=v->credit; v->credit=&d->reclaim.credit;
    int e=0; uint8_t b[32];
    if (!d->phase) {
        unsigned remaining=d->reclaim.credit ? d->reclaim.credit-1u : 0;
        if ((e=publication_stage(v,FAT_P_DELETE))) goto out;
        if (d->entry.index!=UINT32_MAX) {
            if ((e=dir_read(v,d->entry.parent,d->entry.index,b))) goto out;
            b[0]=0xe5;
            if ((e=dir_write(v,d->entry.parent,d->entry.index,b))) goto out;
            identity_changed(v,&d->entry,0,FAT_ID_UNLINK);
        }
        logical_retire(v,&d->reclaim.credit,remaining);
        d->phase=1;
    }
    if (d->phase==1) { if ((e=barrier(v))) goto out; d->phase=2; }
    if (d->phase==2) {
        while (d->slot<d->entry.lfn_count) {
            unsigned remaining=d->reclaim.credit ? d->reclaim.credit-1u : 0;
            if ((e=dir_read(v,d->entry.parent,d->entry.lfn_index+d->slot,b))) goto out;
            b[0]=0xe5;
            if ((e=dir_write(v,d->entry.parent,d->entry.lfn_index+d->slot,b))) goto out;
            logical_retire(v,&d->reclaim.credit,remaining);
            d->slot++;
        }
        d->phase=3;
    }
    if (d->phase==3) { if ((e=barrier(v))) goto out; d->phase=4; }
    e=reclaim_tail(v,&d->reclaim);
    if (!e) {
        (void)logical_hold(v,&d->reclaim.credit,0);
        v->deletion=0; fs_page_free(d);
    }
out:
    v->credit=saved;
    /* Before unlink publication the entry is still visible to a normal
     * delete Retry. Keeping this intent would reclaim its stale chain twice. */
    if (e && !d->phase) {
        (void)logical_hold(v,&d->reclaim.credit,0);
        v->deletion=0; fs_page_free(d);
    }
    return e;
}
void fat_discard_pending(struct fat_volume *v) {
    defrag_redo_forget(v);
    if (v->deletion) { (void)logical_hold(v,&v->deletion->reclaim.credit,0); fs_page_free(v->deletion); v->deletion=0; }
    v->reclaim_shrink=v->link_shrink=0; v->mirror_owner=0;
    (void)logical_hold(v,&v->mirror_credit,0);
}
int fat_remove(struct fat_volume *v, struct fat_entry *file, bool directory) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if (!!(file->attr&FAT_ATTR_DIR)!=directory) return directory ? -FS_ENOTDIR : -FS_EISDIR;
    if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    if (directory) {
        uint32_t i=0; struct fat_entry child;
        while (!(e=fat_next(v,file->first,&i,&child))) if (!path_equal(child.alias,".") && !path_equal(child.alias,"..")) return -FS_ENOTEMPTY;
        if (e!=-FS_ENOENT) return e;
    }
    if (v->dev->logical && v->logical_hold) {
        unsigned sectors=1u+file->lfn_count+(v->type==32 && v->fsinfo ? 1u : 0u);
        if ((e=chain_credit(v,file->first,&sectors))) return e;
        struct fat_delete *d=fs_page_alloc(); if (!d) return -FS_ENOMEM;
        memset(d,0,sizeof(*d)); d->entry=*file; d->reclaim.tail=file->first; d->reclaim.phase=3;
        e=logical_hold(v,&d->reclaim.credit,sectors);
        if (e) { fs_page_free(d); return e; }
        v->deletion=d;
        return finish_delete(v);
    }
    if (file->index!=UINT32_MAX && (e=unlink_entry(v,file))) return e;
    file->chain_generation=chain_stamp(v); /* f3-51c: the chain is being released */
    if ((e=release_chain(v,file->first))) return e;
    return hints(v);
}
/* The caller proves that old and new sets, including retired slots, share
 * one sector. Build that complete image before writesec: a logical DOS
 * provider has no transaction buffer to coalesce separate slot writes. */
static int rename_in_place(struct fat_volume *v,const struct fat_entry *file,struct fat_entry *dest,
                           const uint16_t *u,unsigned n,const uint8_t alias[11]) {
    uint32_t sector; uint8_t image[512];
    int e=dir_sector(v,dest->parent,dest->index,&sector); if (e) return e;
    if ((e=readsec(v,sector,image))) return e;
    for (uint32_t i=file->lfn_index;i<dest->lfn_index;i++) image[(i%16)*32]=0xe5;
    uint8_t sum=checksum(alias);
    for (unsigned j=0;j<dest->lfn_count;j++) {
        uint8_t *b=image+((dest->lfn_index+j)%16)*32;
        unsigned ord=dest->lfn_count-j; memset(b,0,32);
        b[0]=(uint8_t)(ord|(j ? 0 : 64)); b[11]=15; b[13]=sum;
        for (unsigned k=0;k<13;k++) {
            unsigned pos=(ord-1)*13+k; fs_wr16(b+lfn_offsets[k],pos<n ? u[pos] : pos==n ? 0 : 0xffff);
        }
    }
    uint8_t *owner=image+(dest->index%16)*32;
    memset(owner,0,32); memcpy(owner,alias,11); encode_entry(v,owner,dest);
    alias_decode(owner,dest->alias);
    if ((e=path_from_ucs2(u,n,dest->name,sizeof(dest->name)))) return e;
    if (v->transaction) {
        v->transaction->meta->visible=*dest; v->transaction->visible_pending=true;
    }
    if ((e=writesec(v,sector,image))) return e;
    return barrier(v);
}
int fat_rename(struct fat_volume *v, struct fat_entry *file, uint32_t parent, const char *name) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_RO) return -FS_EACCES;
    uint16_t u[256]; unsigned n; if ((e=path_validate_name(name,u,&n))) return e;
    struct fat_entry dest; e=fat_lookup(v,parent,name,&dest);
    if (!e && !(parent==file->parent && dest.index==file->index)) return -FS_EEXIST;
    if (e && e!=-FS_ENOENT) return e;
    uint8_t alias[11]; if ((e=make_alias(v,parent,u,n,alias,file,0,0))) return e;
    dest=*file; dest.parent=parent; dest.lfn_count=name_lfn_count(name,u,n,alias);
    bool in_place=parent==file->parent;
    if (in_place) {
        /* Grow here only when the complete prefix is available. A short
         * entry immediately after '..' must relocate instead of ENOSPC. */
        if (dest.index<dest.lfn_count) in_place=false;
        else for (uint32_t i=dest.index-dest.lfn_count;i<file->lfn_index;i++) {
            uint8_t b[32]; if ((e=dir_read(v,parent,i,b))) return e;
            if (b[0]!=0xe5) { in_place=false; break; }
        }
    }
    if (in_place) {
        uint32_t start=dest.index-dest.lfn_count;
        if (file->lfn_index<start) start=file->lfn_index;
        /* Include retired slots when shrinking, and reused deleted slots
         * when growing. A cache publication alone cannot make multiple
         * sectors durable atomically; relocate with the existing redo. */
        if (start/16!=dest.index/16) in_place=false;
    }
    if (in_place) {
        if ((e=publication_stage(v,FAT_P_RENAME))) return e;
        /* Start the one-sector namespace publication empty. */
        if (v->publication_pending && (e=barrier(v))) return e;
        /* Keep the owning short entry at the SAME index. Extend only into
         * contiguous deleted entries before it; never create two owners. */
        dest.lfn_index=dest.index-dest.lfn_count;
        if ((e=rename_in_place(v,file,&dest,u,n,alias))) return e;
    } else {
        if ((e=rename_publish(v,file,0,&dest,u,n,alias))) return e;
    }
    identity_changed(v,file,&dest,FAT_ID_RENAME);
    *file=dest; return hints(v);
}
/* Replacement reserves names/capacity and publishes one guarded namespace
 * change. Multi-sector changes commit a redo before retiring either owner;
 * recovery selects the new namespace before checking cluster ownership. */
int fat_rename_replace(struct fat_volume *v, struct fat_entry *file,
                       struct fat_entry *replacement, uint32_t parent,
                       const char *name, bool retain_replacement) {
    int e=writable(v); if (e) return e;
    if (file->attr&FAT_ATTR_RO || (replacement && (replacement->attr&FAT_ATTR_RO))) return -FS_EACCES;
    uint16_t u[256]; unsigned n;
    if ((e=path_validate_name(name,u,&n))) return e;
    struct fat_entry existing; e=fat_lookup(v,parent,name,&existing);
    if (!e && !(existing.parent==file->parent && existing.index==file->index) &&
        !(replacement && existing.parent==replacement->parent && existing.index==replacement->index)) return -FS_EEXIST;
    if (e && e!=-FS_ENOENT) return e;
    if (replacement) {
        if (!!(file->attr&FAT_ATTR_DIR)!=!!(replacement->attr&FAT_ATTR_DIR))
            return file->attr&FAT_ATTR_DIR ? -FS_ENOTDIR : -FS_EISDIR;
        if (replacement->attr&FAT_ATTR_DIR) {
            uint32_t cursor=0;
            while (!(e=fat_next(v,replacement->first,&cursor,&existing)))
                if (!path_equal(existing.name,".") && !path_equal(existing.name,"..")) return -FS_ENOTEMPTY;
            if (e!=-FS_ENOENT) return e;
        }
    }
    /* Both entries disappear in this transaction; neither owns a final-name
     * collision. Reserve new slots before publishing either tombstone. */
    uint8_t alias[11]; if ((e=make_alias(v,parent,u,n,alias,file,replacement,0))) return e;
    struct fat_entry dest=*file; dest.parent=parent; dest.lfn_count=name_lfn_count(name,u,n,alias);
    if ((e=rename_publish(v,file,replacement,&dest,u,n,alias))) return e;
    if (replacement) {
        replacement->index=UINT32_MAX;
        if (!retain_replacement) {
            uint32_t chain=replacement->first;
            replacement->first=0; replacement->size=0;
            replacement->chain_generation=chain_stamp(v); replacement->write_cursor=(struct fat_write_cursor){0};
            if ((e=release_chain(v,chain))) return e;
        }
    }
    memcpy(dest.name,name,strlen(name)+1);
    uint8_t raw[32]={0}; memcpy(raw,alias,11); alias_decode(raw,dest.alias);
    identity_changed(v,file,&dest,FAT_ID_RENAME);
    *file=dest;
    return hints(v);
}
int fat_set_metadata(struct fat_volume *v, struct fat_entry *file, uint8_t attr, const struct fat_times *times) {
    context(v,file->name);
    int e=writable(v); if (e) return e;
    if ((attr&~0x37u) || ((attr^file->attr)&FAT_ATTR_DIR)) return -FS_EINVAL;
    struct fat_entry changed=*file; changed.attr=attr; if (times) changed.times=*times;
    e=update(v,&changed);
    if (!e) { identity_changed(v,file,&changed,FAT_ID_ATTR); *file=changed; } /* fx-gap61 w32r3 */
    return e;
}
/* G6: the volume label (Microsoft FAT 1.03: BS_VolLab at boot sector offset
 * 43, or 71 on FAT32, and the root-directory entry with ATTR_VOLUME_ID, the
 * one Windows reads). label is 11 bytes, space padded, already validated
 * and upper case; all spaces removes the label. Both copies are written
 * in one publication; the FAT32 backup boot sector follows the primary. */
int fat_set_label(struct fat_volume *v, const char label[11]) {
    int e=writable(v); if (e) return e;
    bool empty=true; for (unsigned k=0;k<11;k++) if (label[k]!=' ') empty=false;
    if ((e=publication_stage(v,FAT_P_DIRECTORY))) return e;
    uint8_t b[32]; uint32_t found=UINT32_MAX;
    uint64_t limit=v->type==32 ? (uint64_t)v->clusters*v->spc*16 : v->root_entries;
    if (limit>UINT32_MAX) limit=UINT32_MAX;
    struct dir_walk walk; walk_begin(&walk,v,0,0);
    for (uint32_t i=0;i<(uint32_t)limit;i++) {
        if (!(i&127u)) fs_service();
        e=walk_read(v,&walk,0,i,b);
        if (e==-FS_ENOENT || (!e && !b[0])) break;
        if (e) return write_error(v,e);
        if (b[0]!=0xe5 && b[11]!=15 && (b[11]&(FAT_ATTR_VOLUME|FAT_ATTR_DIR))==FAT_ATTR_VOLUME) { found=i; break; }
    }
    uint8_t tenths; uint16_t date,time; fs_timestamp(&date,&time,&tenths);
    if (found!=UINT32_MAX) {
        if ((e=dir_read(v,0,found,b))) return write_error(v,e);
        if (empty) b[0]=0xe5; else memcpy(b,label,11);
        fs_wr16(b+22,time); fs_wr16(b+24,date);
        if ((e=dir_write(v,0,found,b))) return e;
    } else if (!empty) {
        uint32_t slot; if ((e=slots(v,0,1,&slot))) return e;
        memset(b,0,sizeof(b)); memcpy(b,label,11); b[11]=FAT_ATTR_VOLUME;
        fs_wr16(b+22,time); fs_wr16(b+24,date);
        if ((e=dir_write(v,0,slot,b))) return e;
    }
    unsigned ext=v->type==32 ? 64 : 36;
    uint8_t sector[512];
    for (unsigned copy=0;copy<2;copy++) {
        uint32_t at=copy ? (v->type==32 ? v->backup : 0) : 0;
        if (copy && (!at || at>=v->reserved)) break;
        if ((e=readsec(v,at,sector))) return write_error(v,e);
        if (sector[ext+2]!=0x29) break; /* no extended BPB: no BS_VolLab */
        memcpy(sector+ext+7,empty ? "NO NAME    " : label,11);
        if ((e=writesec(v,at,sector))) return e;
    }
    for (unsigned k=0;k<11;k++) v->volume_label[k]=label[k];
    v->volume_label[11]=0;
    for (unsigned k=11;k && v->volume_label[k-1]==' ';k--) v->volume_label[k-1]=0;
    return barrier(v);
}
/* One ownership bit per cluster, at most 1 MiB of ordinary PMM pages.
 * A failed allocation falls back to the existing reserved cache workspace;
 * every pass revisits all chains, so cross-links spanning passes remain
 * detectable. No reclamation is issued until ALL validation passes finish. */
#define SCAN_PAGES 256u
/* Enough frames for every path representable by the public path contract
 * (one-character components plus separators), including the root frame. */
#define SCAN_DEPTH ((FS_PATH_CHARS+1u)/2u+1u)
struct fat_scan_state {
    void *pages[SCAN_PAGES];
    uint32_t page_count, begin, end, log_eof[3];
    bool workspace;
};
static bool scan_owned(struct fat_volume *v, struct fat_scan_state *s, uint32_t c, bool set) {
    if (c<s->begin || c>=s->end) return false;
    uint32_t off=(c-s->begin)/8;
    uint8_t *b=s->workspace ? cache_workspace_byte(v->cache,off) :
        (uint8_t *)s->pages[off/4096]+off%4096;
    uint8_t bit=(uint8_t)(1u<<(c%8)); bool old=(*b&bit)!=0;
    if (set) *b|=bit;
    return old;
}
static void scan_release(struct fat_volume *v, struct fat_scan_state *s) {
    if (s->workspace) cache_workspace_end(v->cache);
    for (unsigned i=0;i<s->page_count;i++) { fs_page_free(s->pages[i]); fs_service(); }
}
static int scan_memory(struct fat_volume *v, struct fat_scan_state *s) {
    v->scan_needed_bytes=(v->scan_extent+7)/8;
    uint32_t pages=(v->scan_needed_bytes+4095)/4096;
    if (pages>SCAN_PAGES) pages=SCAN_PAGES;
    for (;s->page_count<pages;s->page_count++) {
        fs_service(); /* <=18 us allocation/zero per private scan page */
        s->pages[s->page_count]=fs_normal_page_alloc();
        if (!s->pages[s->page_count]) break;
    }
    if (s->page_count==pages) { v->scan_available_bytes=pages*4096; return 0; }
    for (unsigned i=0;i<s->page_count;i++) { fs_page_free(s->pages[i]); fs_service(); }
    s->page_count=0;
    v->scan_available_bytes=v->cache->workspace_pages*4096;
    int e=cache_workspace_begin(v->cache,v->scan_available_bytes);
    if (!e && v->scan_available_bytes) s->workspace=true;
    else { if (!e) cache_workspace_end(v->cache); v->scan_available_bytes=0; }
    if (klog) klog("[storage] scan_memory needed_bytes=%u available_bytes=%u budget_bytes=%u fallback=passes error=%d",
        v->scan_needed_bytes,v->scan_available_bytes,SCAN_PAGES*4096,s->workspace ? 0 : e ? e : -FS_ENOMEM);
    if (!s->workspace) { v->diagnostic="ownership bitmap unavailable"; return e ? e : -FS_ENOMEM; }
    return 0;
}
static void scan_reset(struct fat_volume *v, struct fat_scan_state *s, uint32_t begin) {
    s->begin=begin;
    uint32_t count=v->scan_available_bytes*8;
    s->end=v->scan_extent-begin<count ? v->scan_extent : begin+count;
    uint32_t pages=((s->end-begin+7)/8+4095)/4096;
    for (unsigned i=0;i<pages;i++) {
        void *p=s->workspace ? v->cache->workspace[i] : s->pages[i];
        memset(p,0,4096);
        fs_service(); /* 8 us per completed clear */
    }
    memset(s->log_eof,0,sizeof(s->log_eof));
}
static int scan_pair(struct fat_volume *v, uint32_t c, uint32_t *a, uint32_t *b) {
    int e=get_copy(v,v->active_fat,c,a); if (e) return e;
    *b=*a;
    if (v->fats==2 && !(v->ro_reasons&FAT_RO_ACTIVE_ONLY)) return get_copy(v,1,c,b);
    return 0;
}
static bool eof_detach(struct fat_volume *v, uint32_t c, uint32_t a, uint32_t b) {
    return !split12(v,c) && ((eoc(v,a) && (eoc(v,b)||valid(v,b))) || (eoc(v,b) && valid(v,a)));
}
/* Called only after the complete read-only ownership proof. The proof
 * follows a recorded growth in either mirror, including its empty target;
 * finishing that link therefore changes no ownership. Retain the intent
 * through the mirror barrier so recovery can itself be interrupted. */
static int repair_directory_growth(struct fat_volume *v, uint32_t first) {
    if (!first) return 0; /* FAT12/16 fixed root */
    uint32_t c=first;
    for (uint32_t i=0;i<v->clusters;i++) {
        uint32_t a,b,next; int e=scan_pair(v,c,&a,&b); if (e) return e;
        int intent=dir_growth_intent(v,first,c,a,b,&next); if (intent<0) return intent;
        if (intent) {
            if (a!=b) v->repaired_copies++;
            if ((e=finish_directory_growth(v,c,next))) return e;
            c=next; continue;
        }
        if (a!=b) { v->ro_reasons|=FAT_RO_COPIES;fat_revoke_write(v,"fat_copies",c);return -FS_EUCLEAN; }
        if (eoc(v,a)) return 0;
        if (!valid(v,a)) return corrupt(v,"chain_link",a);
        c=a;
    }
    return corrupt(v,"chain_cycle",c);
}
static int scan_chain(struct fat_volume *v, struct fat_scan_state *s, uint32_t first, uint32_t size, bool dir, bool reserved_log) {
    if (!first) return size || dir ? corrupt(v,"missing_chain",first) : 0;
    uint32_t cb=(uint32_t)v->spc*512, needed=size/cb+(size%cb!=0);
    /* Ordinary write-behind can leave an incomplete allocation beyond the
     * published EOF. It is not file data or an ownership claim. Prove every
     * visible prefix first; recovery detaches EOF before bitmap reclamation.
     * Reserved boot logs still prove their whole text-recovery chain. */
    if (!dir && !reserved_log && !needed) {
        if (!valid(v,first)) return corrupt(v,"chain_owner",first);
        v->unproved_tails=true;
        v->ro_reasons|=FAT_RO_DIRTY; return 0;
    }
    uint32_t c=first, anchor=first, power=1, distance=0;
    for (uint32_t length=0;length<v->clusters;length++) {
        if (!(length&127)) fs_service();
        if (!valid(v,c) || scan_owned(v,s,c,true)) return corrupt(v,"chain_owner",c);
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return e;
        /* A directory intent must be followed in EVERY bitmap window,
         * even when the active copy still says EOC outside this window. */
        if (dir || (c>=s->begin && c<s->end)) {
            uint32_t other;
            if ((e=scan_pair(v,c,&n,&other))) return e;
            if (n!=other) {
                /* The file length identifies EOF during this traversal;
                 * no second per-cluster bitmap is needed. Every other
                 * owned disagreement within the proven prefix gates writes. */
                uint32_t next; int intent=dir ? dir_growth_intent(v,first,c,n,other,&next) : 0;
                if (intent<0) return intent;
                if (intent) { n=next;v->ro_reasons|=FAT_RO_DIRTY; }
                else if (!dir && length+1==needed && eof_detach(v,c,n,other)) {
                    v->ro_reasons|=FAT_RO_DIRTY;
                    if (!reserved_log) v->unproved_tails=true;
                }
                else { v->ro_reasons|=FAT_RO_COPIES;fat_revoke_write(v,"fat_copies",c); }
            }
        }
        if (eoc(v,n)) {
            if ((uint64_t)(length+1)*cb<size) return corrupt(v,"short_chain",c);
            if (!dir && length+1>needed) v->ro_reasons|=FAT_RO_DIRTY;
            return 0;
        }
        if (!valid(v,n)) return corrupt(v,"chain_link",n);
        if (!dir && !reserved_log && length+1==needed && !split12(v,c)) {
            v->unproved_tails=true;
            v->ro_reasons|=FAT_RO_DIRTY; return 0;
        }
        /* Brent cycle detection also bounds a cycle outside this pass. */
        if (n==anchor) return corrupt(v,"chain_cycle",n);
        if (++distance==power) { anchor=n;distance=0;power*=2; }
        c=n;
    }
    return corrupt(v,"chain_cycle",c);
}
static void find_logs(struct fat_volume *v) {
    struct fat_entry entry;
    v->log_directory=UINT32_MAX;
    int e=fat_lookup(v,v->type==32 ? v->root : 0,"SYSTEM",&entry);
    if (e || !(entry.attr&FAT_ATTR_DIR)) return;
    uint32_t parent=entry.first;
    struct fat_entry marker;
    /* Recovery runs before namespace views bind. Use the same physical
     * baseline selector as mount.c, never the logical /System alias. */
    if (!fat_lookup(v,parent,"UPDATE",&marker) && (marker.attr&FAT_ATTR_DIR) &&
        !fat_lookup(v,marker.first,"NATIVE.LAY",&marker) && !(marker.attr&FAT_ATTR_DIR)) {
        e=fat_lookup(v,v->type==32 ? v->root : 0,"CIUKIOS",&entry);
        if (e || !(entry.attr&FAT_ATTR_DIR)) return;
        e=fat_lookup(v,entry.first,"SYSTEM",&entry);
        if (e || !(entry.attr&FAT_ATTR_DIR)) return;
        parent=entry.first;
    }
    e=fat_lookup(v,parent,"LOGS",&entry);
    if (!e && (entry.attr&FAT_ATTR_DIR)) v->log_directory=entry.first;
}
static bool boot_log(struct fat_volume *v, uint32_t dir, const struct fat_entry *file) {
    return dir==v->log_directory &&
        (path_equal(file->alias,"BOOT.LOG") || path_equal(file->alias,"BOOT1.LOG") || path_equal(file->alias,"BOOT2.LOG"));
}
/* Reservations are zero-initialized before ownership is published. The log
 * writer emits text followed by zero padding, with a possible zero gap before
 * the runtime ring. Recover only within the already proved owned chain and
 * the fixed reservation budget; never search free clusters or another mirror.
 * Plain text has no checksum: a text-like torn sector cannot be distinguished
 * from a short record. A malformed sector stops recovery before that sector. */
static int recover_log_size(struct fat_volume *v, struct fat_entry *file) {
    if (!file->first || file->size>=BOOTLOG_LIMIT) return 0;
    /* Start in the last published sector, even for an aligned EOF: a cut
     * during finalization may already have detached its following cluster. */
    uint32_t cb=(uint32_t)v->spc*512, pos=(file->size ? file->size-1 : 0)&~511u, c, zeros=0;
    int e=chain_at(v,file->first,pos/cb,&c); if (e) return e;
    for (uint32_t walked=0;walked<v->clusters;walked++) {
        for (unsigned off=pos%cb;off<cb && pos<BOOTLOG_LIMIT;off+=512,pos+=512) {
            fs_service();
            uint8_t sector[512];
            if ((e=readsec(v,cluster_sector(v,c)+off/512,sector))) return e;
            unsigned length=0;
            while (length<512 && sector[length]) {
                uint8_t ch=sector[length];
                if ((ch<32 && ch!='\t' && ch!='\r' && ch!='\n') || ch==127) return 0;
                length++;
            }
            for (unsigned i=length;i<512;i++) if (sector[i]) return 0;
            if (length && pos+length>file->size) file->size=pos+length;
            /* fx-t31-ui review: zero sectors are skipped (the prefix/ring
             * gap, a torn batch), but a zero run longer than the protected
             * prefix (the largest legitimate gap) ends the text: an unclean
             * mount no longer reads every reserved zero sector of the three
             * logs up to BOOTLOG_LIMIT. */
            zeros=length ? 0 : zeros+512;
            if (zeros>BOOTLOG_PROTECTED+BOOTLOG_BATCH) return 0;
        }
        if (pos>=BOOTLOG_LIMIT) return 0;
        uint32_t next;
        if ((e=fat_get_cluster(v,c,&next))) return e;
        if (eoc(v,next)) return 0;
        if (!valid(v,next)) return corrupt(v,"log_recovery_chain",next);
        c=next;
    }
    return corrupt(v,"log_recovery_cycle",c);
}
/* Called only after every ownership pass has finished. Publish/detach before
 * freeing, so another power cut restarts the same repair. Directory discovery
 * reuses scan_tree's bounded stack instead of a byte-per-cluster head map. */
static int repair_file_tail(struct fat_volume *v, uint32_t dir, struct fat_entry *file) {
    uint32_t tail=file->first, last=0, a=0, b=0;int e;
    bool log=boot_log(v,dir,file), excess=true;
    if (file->size) {
        if ((e=chain_at(v,file->first,(file->size-1)/((uint32_t)v->spc*512),&last)) ||
            (e=scan_pair(v,last,&a,&b))) return e;
        tail=a;
        /* Imported FAT12 split tails cannot be detached atomically. */
        if (split12(v,last)) return 0;
        if (eoc(v,tail) && a==b) {
            if (!log || !(file->size%((uint32_t)v->spc*512))) return 0;
            excess=false;
        }
    } else if (!tail) return 0;
    if (!log) {
        /* The preceding ownership proof covers all published file prefixes.
         * Never follow/free an unflushed tail: it may be incomplete in one
         * FAT copy or reach a cluster owned by another file. Detach only the
         * proven EOF, then let scan_reclaim free unowned bitmap entries. */
        if (!file->size) {
            file->first=0; file->chain_generation=chain_stamp(v);
            file->write_cursor=(struct fat_write_cursor){0};
            return update(v,file);
        }
        if (eoc(v,a) && a==b) return 0;
        file->chain_generation=chain_stamp(v); file->write_cursor=(struct fat_write_cursor){0};
        if ((e=publication_stage(v,FAT_P_LINK)) || (e=set_cluster(v,last,mask(v))) || (e=barrier(v))) return e;
        if (a!=b) v->repaired_copies++;
        return 0;
    }
    uint32_t published=file->size;
    if (log) {
        if ((e=recover_log_size(v,file))) return e;
        /* If recovery moves EOF beyond an interrupted detach, restore the
         * proved active link in both copies before publishing the larger size.
         * Otherwise a second cut could expose a short chain in that mirror. */
        if (file->size>published && a!=b &&
            ((e=publication_stage(v,FAT_P_LINK)) || (e=set_cluster(v,last,a)) || (e=barrier(v)))) return e;
    }
    if (!excess && file->size==published) return 0;
    if ((e=fat_publish_reserved(v,file,true))) return e;
    if (a!=b) {
        /* If the active copy was already EOC, publish_reserved had no
         * active tail to detach. Normalize the other mirror before reclaim. */
        if (eoc(v,a) && ((e=publication_stage(v,FAT_P_LINK)) || (e=set_cluster(v,last,mask(v))) || (e=barrier(v)))) return e;
        v->repaired_copies++;
    }
    if (log) {
        v->repaired_logs++;
        if (klog) klog("[storage] log_repair file=%s action=%s recovered_bytes=%u size=%u",
            file->alias,file->size>published ? "extended" : "finalized",file->size-published,file->size);
    }
    return 0;
}
static int scan_tree(struct fat_volume *v, struct fat_scan_state *s, bool repair) {
    struct { uint32_t dir, cursor; } stack[SCAN_DEPTH];
    unsigned depth=1; int e;
    stack[0].dir=v->type==32 ? v->root : 0;stack[0].cursor=0;
    if (!repair && v->type==32 && (e=scan_chain(v,s,v->root,0,true,false))) return e;
    if (repair && (e=repair_directory_growth(v,stack[0].dir))) return e;
    while (depth) {
        fs_service();
        struct fat_entry file;
        uint32_t dir=stack[depth-1].dir;
        e=fat_next(v,dir,&stack[depth-1].cursor,&file);
        if (e==-FS_ENOENT) { depth--;continue; }
        if (e) return e;
        if (path_equal(file.alias,".") || path_equal(file.alias,"..")) continue;
        context(v,file.name);
        if (file.attr&0xc0) return corrupt(v,"directory_attributes",file.first);
        if (!repair && (e=scan_chain(v,s,file.first,file.size,(file.attr&FAT_ATTR_DIR)!=0,boot_log(v,dir,&file)))) return e;
        if (file.attr&FAT_ATTR_DIR) {
            if (depth==SCAN_DEPTH) return corrupt(v,"directory_depth_limit",file.first);
            if (repair && (e=repair_directory_growth(v,file.first))) return e;
            stack[depth].dir=file.first;stack[depth++].cursor=0;
        } else if (repair) {
            if ((e=repair_file_tail(v,dir,&file))) return e;
        } else if (file.size && dir==v->log_directory) {
            const char *names[]={"BOOT.LOG","BOOT1.LOG","BOOT2.LOG"};
            for (unsigned i=0;i<3;i++) if (path_equal(file.alias,names[i]))
                if ((e=chain_at(v,file.first,(file.size-1)/((uint32_t)v->spc*512),&s->log_eof[i]))) return e;
        }
    }
    return 0;
}
static bool log_detach(struct fat_volume *v, struct fat_scan_state *s, uint32_t c, uint32_t a, uint32_t b) {
    for (unsigned i=0;i<3;i++) if (s->log_eof[i]==c)
        return eof_detach(v,c,a,b);
    return false;
}
static int scan_census(struct fat_volume *v, bool repair, bool *agree) {
    /* After the read-only proof, only file EOF detach can change this
     * unpublished/read-only volume. Its allocation never extends the FAT. */
    uint32_t end=repair ? v->scan_extent : v->clusters+2;
    v->free_clusters=v->clusters-(end-2);v->next_free=end<v->clusters+2 ? end : 2;
    if (!repair) v->scan_extent=2;
    for (uint32_t c=0;c<end;c++) {
        if (!(c&127)) fs_service();
        uint32_t a,b;int e=scan_pair(v,c,&a,&b); if (e) return e;
        if (c==1 && cleanbit(v)) {
            if (!(b&cleanbit(v))) v->ro_reasons|=FAT_RO_DIRTY;
            if (!(b&errorbit(v))) v->ro_reasons|=FAT_RO_IO_FLAG;
            a|=cleanbit(v)|errorbit(v);b|=cleanbit(v)|errorbit(v);
        }
        if (a!=b) { *agree=false; if (c<2) v->ro_reasons|=FAT_RO_COPIES; }
        if (c<2) continue;
        if (a || b) { if (!repair) v->scan_extent=c+1; }
        if (!a && !b) { if (!v->free_clusters || c<v->next_free) v->next_free=c;v->free_clusters++; }
        /* Obvious malformed links are cheap to reject even on clean media. */
        if (a && !eoc(v,a) && a!=mask(v)-8 && (!valid(v,a) || a==c)) *agree=false;
    }
    /* fx-sshdisk Part B: the pass above counted every free cluster of the
     * active and mirror FATs (a repair pass: below the proved extent; every
     * cluster from scan_extent up is zero in both copies), so the count is
     * exact. FSInfo's "unknown" (0xFFFFFFFF, written by ScanDisk's repair or
     * another system) is resolved here, as Windows 98 ScanDisk recomputes
     * FSI_Free_Count (fatgen103: 0xFFFFFFFF "must be computed"). Before this
     * a full mount after the boot-time repair kept free_unknown with no
     * census, and fat_free_estimate answered 0 bytes (trial boot 42). */
    v->free_unknown=false;
    return 0;
}
static int scan_check(struct fat_volume *v, struct fat_scan_state *s) {
    for (uint32_t c=s->begin<2 ? 2 : s->begin;c<s->end;c++) {
        if (!(c&127)) fs_service();
        uint32_t a,b;int e=scan_pair(v,c,&a,&b); if (e) return e;
        bool owned=scan_owned(v,s,c,false), diff=a!=b;
        /* Owned mirror differences were checked with the published file
         * length in scan_chain; this pass only counts unowned allocation. */
        if (!owned && (a || diff) && (a!=mask(v)-8 || diff)) v->lost_clusters++;
    }
    return 0;
}
static uint32_t repair_value(struct fat_volume *v, struct fat_scan_state *s, uint32_t c, uint32_t a, uint32_t b) {
    if (scan_owned(v,s,c,false)) return a!=b && log_detach(v,s,c,a,b) ? mask(v) : a;
    return a==mask(v)-8 || b==mask(v)-8 ? mask(v)-8 : 0;
}
static int scan_reclaim(struct fat_volume *v, struct fat_scan_state *s) {
    int stage_error=publication_stage(v,FAT_P_RECLAIM); if (stage_error) return stage_error;
    /* FAT12's packed entries overlap; its small volumes retain the existing
     * preserving writer. FAT16/32 coalesce all changes in each FAT sector. */
    uint8_t a[512],b[512];uint32_t sector=UINT32_MAX;bool dirty_a=false,dirty_b=false;
    for (uint32_t c=s->begin<2 ? 2 : s->begin;c<=s->end;c++) {
        uint32_t sec=c==s->end ? UINT32_MAX : offset(v,c)/512;
        if (sector!=sec && sector!=UINT32_MAX) {
            int e=0;
            if (dirty_a) e=writesec(v,v->reserved+sector,a);
            if (!e && dirty_b) e=writesec(v,v->reserved+v->fat_sectors+sector,b);
            if (e) return e;
            dirty_a=dirty_b=false;
        }
        if (c==s->end) break;
        if (!(c&127)) fs_service();
        uint32_t av,bv;int e=scan_pair(v,c,&av,&bv); if (e) return e;
        uint32_t n=repair_value(v,s,c,av,bv);
        if (v->type!=12 && sector!=sec) {
            if ((e=readsec(v,v->reserved+sec,a))) return e;
            if (v->fats==2 && (e=readsec(v,v->reserved+v->fat_sectors+sec,b))) return e;
            sector=sec;
        }
        if (av==n && bv==n) continue;
        bool owned=scan_owned(v,s,c,false);
        if (!owned && n==0) {
            v->repaired_lost++;
            if (av || bv) { v->free_clusters++;if (c<v->next_free) v->next_free=c; }
        }
        if (av!=bv) v->repaired_copies++;
        if (v->type==12) { if ((e=set_cluster(v,c,n))) return e;continue; }
        unsigned off=offset(v,c)%512;
        if (v->type==32) {
            if (av!=n) { fs_wr32(a+off,(fs_rd32(a+off)&0xf0000000)|n);dirty_a=true; }
            if (v->fats==2 && bv!=n) { fs_wr32(b+off,(fs_rd32(b+off)&0xf0000000)|n);dirty_b=true; }
        } else {
            if (av!=n) { fs_wr16(a+off,(uint16_t)n);dirty_a=true; }
            if (v->fats==2 && bv!=n) { fs_wr16(b+off,(uint16_t)n);dirty_b=true; }
        }
    }
    return 0;
}
static int scan_after_census(struct fat_volume *v, bool repair, bool explicit_check, bool agree) {
    int e;
    v->unproved_tails=false;
    if (!repair && !explicit_check && cleanbit(v) && agree &&
        !(v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG|FAT_RO_CORRUPT|FAT_RO_ACTIVE_ONLY))) {
        v->scan_fast=true;v->scan_complete=true;return 0;
    }
    find_logs(v);
    struct fat_scan_state s={0};
    if ((e=scan_memory(v,&s))) return e;
    for (uint32_t begin=0;begin<v->scan_extent;begin=s.end) {
        scan_reset(v,&s,begin);v->scan_passes++;
        if ((e=scan_tree(v,&s,false)) || (e=scan_check(v,&s))) goto out;
    }
    if (v->lost_clusters) v->ro_reasons|=FAT_RO_LOST;
    v->scan_complete=true;
    if (repair && !(v->ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT))) {
        if ((e=scan_tree(v,&s,true))) goto out;
        if (v->scan_passes==1) e=scan_reclaim(v,&s);
        else for (uint32_t begin=0;!e && begin<v->scan_extent;begin=s.end) {
            scan_reset(v,&s,begin);
            if (!(e=scan_tree(v,&s,false))) e=scan_reclaim(v,&s);
        }
        if (e || (e=barrier(v)) || (e=hints(v))) goto out;
        v->lost_clusters=0;v->ro_reasons&=~FAT_RO_LOST;
    }
out:
    scan_release(v,&s);return e;
}
static int scan_volume(struct fat_volume *v, bool repair, bool explicit_check) {
    if (v->layout_recovery) return -FS_EUCLEAN;
    if (!v->layout_checked) { int e=fat_layout_probe(v);if (e) return e; }
    v->scan_complete=false;v->scan_fast=false;v->scan_passes=0;
    v->ro_reasons&=~(FAT_RO_LOST|FAT_RO_COPIES);v->lost_clusters=0;
    bool agree=true;int e=scan_census(v,repair,&agree);if (e) return e;
    return scan_after_census(v,repair,explicit_check,agree);
}
/* Explicit diagnostics always check ownership, including clean volumes. */
int fat_scan(struct fat_volume *v) {
    if (v->layout_recovery) return -FS_EUCLEAN;
    if (v->mount_pending) {
        fat_census_end(v); v->mount_pending=false;
    }
    uint32_t began=fs_now_ms();
    struct fat_prepare_cache *p=0;
    if (!v->prepare_cache) {
        p=alloc_windows(v);if (!p) return -FS_ENOMEM;v->prepare_cache=p;
    }
    int e=defrag_namespace_ready(v);
    if (!e) e=scan_volume(v,false,true);
    v->scan_ms=fs_now_ms()-began;
    if (!e) v->scan_deferred=false;
    if (p) { v->prepare_cache=0;fs_contig_free(p,sizeof(*p)); }
    return e;
}
/* fx-inuse round 3: the restart pins (struct fat_volume pin_slots). A slot
 * record names its object while the entry there has the recorded first
 * cluster, creation stamp and directory bit. */
static bool pin_names(const struct fat_pin_slot *p,const struct fat_entry *e)
{
    return p->parent==e->parent && p->index==e->index && p->first==e->first && p->dir==((e->attr&FAT_ATTR_DIR)!=0) &&
           p->create_date==e->times.create_date && p->create_time==e->times.create_time &&
           p->create_tenths==e->times.create_tenths;
}
/* A pinned file stays where it is: moving its chain changes the first
 * cluster its restart identity binds. */
static bool defrag_pinned_file(const struct fat_volume *v,const struct fat_entry *file)
{
    for(unsigned i=0;v->pin_slots && i<v->pin_slot_count;i++) if(pin_names(&v->pin_slots[i],file)) return true;
    return false;
}
/* A directory relocation gives the directory a new first cluster: a pinned
 * folder's identity, and the parent half of every pinned entry's slot in it. */
static bool defrag_pinned_dir(const struct fat_volume *v,uint32_t first)
{
    for(unsigned i=0;v->pin_slots && i<v->pin_slot_count;i++) {
        const struct fat_pin_slot *p=&v->pin_slots[i];
        if(p->parent==first || (p->dir && p->first==first)) return true;
    }
    return false;
}
void fat_pin_moved(struct fat_volume *v,const struct fat_entry *before,const struct fat_entry *after)
{
    if(!v || !before || !after || !v->pin_slots) return;
    for(unsigned i=0;i<v->pin_slot_count;i++) {
        struct fat_pin_slot *p=&v->pin_slots[i];
        if(p->moved ? p->moved_parent!=before->parent || p->moved_index!=before->index : !pin_names(p,before)) continue;
        /* the object itself moved: first cluster, stamp and kind are unchanged */
        if(after->first!=p->first || ((after->attr&FAT_ATTR_DIR)!=0)!=p->dir || after->times.create_date!=p->create_date ||
           after->times.create_time!=p->create_time || after->times.create_tenths!=p->create_tenths) continue;
        p->moved_parent=after->parent; p->moved_index=after->index; p->moved=true;
    }
}
#include "fat_rename_journal.inc"
#include "fat_defrag_compact.inc"

static int reject(struct fat_volume *v, const char *why) { v->diagnostic=why; v->mounted=false; return -FS_EINVAL; }
static void mount_notice(struct fat_volume *v, const char *field, unsigned value) {
    if (klog) klog("[storage] fat mount field=%s value=%u action=ignore start=%llu",
                   field,value,(unsigned long long)v->start);
}
/* boot_out: optional; receives the 512 bytes read from sector 0 (fx-usbstick
 * round 3: the removable medium's identity, without a second read). */
static int mount_volume(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors, bool wr, bool preparing, bool lazy, struct fat_prepare_cache *private, uint8_t *boot_out) {
    memset(v,0,sizeof(*v)); v->cache=cache; v->dev=dev; v->start=start; v->sectors=sectors;
    /* fx-dosvm-beta1: a logical provider carries one mount; its FAT window
     * (fx-fatwindow: when its owner attached one) starts empty. */
    if (dev && dev->logical) {
        struct blkdev_fat_window *w=__atomic_load_n(&dev->fat_window,__ATOMIC_ACQUIRE);
        if (w) memset(w->slot,0,sizeof(w->slot));
        blkdev_fat_changed(dev);
    }
    v->preparing=preparing; v->prepare_cache=private;
    if (!dev || dev->sector_size!=512 || !sectors || start>=dev->capacity || sectors>dev->capacity-start) return reject(v,"device/partition bounds");
    uint8_t b[512], other[512]; int e=readsec(v,0,b); if (e) return e;
    if (boot_out) memcpy(boot_out,b,sizeof(b));
    /* fx-usbstick round 2 (I1): logical sectors of 512 to 4096 bytes, as
     * Linux v6.12 fs/fat/inode.c fat_fill_super (fat_read_bpb: a power of
     * two from 512 to 4096; "logical sector size too small for device" below
     * the device's logical block). The BPB counts logical sectors; the
     * volume is kept in 512-byte units (the block cache's), so every BPB
     * extent is scaled by bps/512 once here, and a cluster stays at most
     * 64 KiB (128 units, Microsoft FAT specification BPB_SecPerClus). */
    uint32_t bps=fs_rd16(b+11);
    if (fs_rd16(b+510)!=0xaa55 || (bps!=512 && bps!=1024 && bps!=2048 && bps!=4096)) return reject(v,"BPB signature/sector size");
    if (bps<blkdev_logical_block_size(dev)) return reject(v,"BPB sector size below the device's logical block");
    uint32_t k=bps/512;
    if (b[0]!=0xe9 && !(b[0]==0xeb && b[2]==0x90)) mount_notice(v,"boot_jump",b[0]);
    v->spc=b[13]; v->reserved=fs_rd16(b+14); v->fats=b[16]; v->root_entries=fs_rd16(b+17); v->media=b[21];
    uint32_t total=fs_rd16(b+19); if (!total) total=fs_rd32(b+32);
    uint32_t fat16=fs_rd16(b+22); v->fat_sectors=fat16 ? fat16 : fs_rd32(b+36);
    if (!v->spc || (v->spc&(v->spc-1)) || v->spc>128/k || !v->reserved || !v->fats || v->fats>2 || !v->fat_sectors || !total || (uint64_t)total*k>sectors || (v->media!=0xf0 && v->media<0xf8)) return reject(v,"BPB geometry");
    uint64_t roots=((uint64_t)v->root_entries*32+bps-1)/bps;
    uint64_t data=(uint64_t)v->reserved+(uint64_t)v->fats*v->fat_sectors+roots;
    if (data>=total) return reject(v,"BPB extent overflow");
    v->spc=(uint8_t)(v->spc*k); v->reserved*=k; v->fat_sectors*=k; data*=k;
    v->sectors=(uint64_t)total*k; v->root_sector=v->reserved+v->fats*v->fat_sectors; v->data_sector=(uint32_t)data;
    v->clusters=(uint32_t)((v->sectors-v->data_sector)/v->spc);
    v->type=v->clusters<4085 ? 12 : v->clusters<65525 ? 16 : 32;
    unsigned ext=v->type==32 ? 64 : 36;
    if (b[ext+2]==0x29) {
        v->volume_serial=fs_rd32(b+ext+3);
        memcpy(v->volume_label,b+ext+7,11);
        for (unsigned i=0;i<11;i++) if ((uint8_t)v->volume_label[i]<32 || (uint8_t)v->volume_label[i]>126) v->volume_label[i]='?';
        for (unsigned i=11;i && v->volume_label[i-1]==' ';i--) v->volume_label[i-1]=0;
        if (!strncmp(v->volume_label,"NO NAME",8)) v->volume_label[0]=0;
    }
    if (!v->clusters || v->clusters>=0x0ffffff5 || ((uint64_t)(v->clusters+2)*v->type+7)/8>(uint64_t)v->fat_sectors*512) return reject(v,"FAT capacity/cluster count");
    if ((v->type==32 && (fat16 || v->root_entries || fs_rd16(b+19))) || (v->type!=32 && (!fat16 || !v->root_entries || (v->root_entries%16)))) return reject(v,"cluster type contradicts BPB layout");
    /* Resource Kit Appendix B: DMF distribution disks are read-only. CHS
     * describes this format only; it never gates generic FAT12 USB/images.
     * See docs/validation/f1-115b-native-fat12.md. */
    if (v->type==12 && total==3360 && fs_rd16(b+24)==21 && fs_rd16(b+26)==2)
        v->ro_reasons|=FAT_RO_DMF;
    if (v->type==32) {
        v->root=fs_rd32(b+44); v->fsinfo=fs_rd16(b+48); v->backup=fs_rd16(b+50);
        /* Logical sector numbers in 512-byte units (FSInfo's signatures
         * and counts are in the first 512 bytes of its sector). */
        if (k>1) {
            v->fsinfo=(uint16_t)((uint32_t)v->fsinfo*k>0xffffu ? 0xffffu : v->fsinfo*k);
            if (v->backup!=0xffff) v->backup=(uint16_t)((uint32_t)v->backup*k>0xfffeu ? 0xffffu : v->backup*k);
        }
        uint16_t flags=fs_rd16(b+40);
        if (!valid(v,v->root)) return reject(v,"FAT32 root geometry");
        if (fs_rd16(b+42)) mount_notice(v,"version",fs_rd16(b+42));
        if (flags&0xff70) mount_notice(v,"reserved_flags",flags);
        /* Zero/absent/out-of-range FSInfo is not a filesystem extent. Use
         * zero internally to disable every hint write, including rebases. */
        if (!v->fsinfo || v->fsinfo>=v->reserved || v->fsinfo==v->backup) {
            mount_notice(v,"fsinfo_location",v->fsinfo); v->fsinfo=0;
        }
        if (v->backup!=0 && v->backup!=0xffff && v->backup>=v->reserved) {
            mount_notice(v,"backup_location",v->backup); v->backup=0;
        }
        if (flags&0x80) {
            v->active_fat=(uint8_t)(flags&15); if (v->active_fat>=v->fats) return reject(v,"active FAT index");
            v->ro_reasons|=FAT_RO_ACTIVE_ONLY;
        } else if (flags&15) mount_notice(v,"mirrored_active_bits",flags&15);
        v->free_unknown=true; v->free_clusters=v->clusters; v->next_free=2;
        if (v->fsinfo) {
            if ((e=readsec(v,v->fsinfo,other))) return e;
            if (fs_rd32(other)!=0x41615252 || fs_rd32(other+484)!=0x61417272 || fs_rd32(other+508)!=0xaa550000) {
                mount_notice(v,"fsinfo_signatures",v->fsinfo); v->fsinfo=0;
            } else {
                uint32_t free=fs_rd32(other+488), next=fs_rd32(other+492);
                /* fx-sshdisk: while unknown, free_clusters is an upper
                 * bound (every cluster), never 0: the allocator and
                 * fat_free_estimate read it until a count replaces it. */
                v->free_clusters=free<=v->clusters ? free : v->clusters;
                v->free_unknown=free>v->clusters; /* FSI_Free_Count: unknown */
                v->next_free=valid(v,next) ? next : 2;
            }
        }
        if (v->backup && v->backup!=0xffff) {
            if ((e=readsec(v,v->backup,other))) return e;
            if (memcmp(b+11,other+11,79) || fs_rd16(other+510)!=0xaa55) v->ro_reasons|=FAT_RO_CORRUPT;
        }
    }
    uint32_t zero=0,one=0;
    for (unsigned copy=0;copy<v->fats;copy++) {
        uint32_t z,o;
        unsigned f=(v->ro_reasons&FAT_RO_ACTIVE_ONLY) ? v->active_fat : copy;
        if ((e=get_copy(v,f,0,&z)) || (e=get_copy(v,f,1,&o))) return e;
        if (z!=((mask(v)&~255u)|v->media) || (v->type==12 ? !eoc(v,o) : (o|(cleanbit(v)|errorbit(v)))!=mask(v))) {
            mount_notice(v,"reserved_entries",f); v->ro_reasons|=FAT_RO_CORRUPT;
        }
        if (copy && (z!=zero || ((o^one)&~(cleanbit(v)|errorbit(v))))) v->ro_reasons|=FAT_RO_COPIES;
        zero=z;one=o;
        if (cleanbit(v) && !(one&cleanbit(v))) v->ro_reasons|=FAT_RO_DIRTY;
        if (errorbit(v) && !(one&errorbit(v))) v->ro_reasons|=FAT_RO_IO_FLAG;
    }
    if (!wr) v->ro_reasons|=FAT_RO_REQUEST;
    if (!dev->write) v->ro_reasons|=FAT_RO_WRITE_PROTECTED;
    if (!blkdev_durable(dev)) v->ro_reasons|=FAT_RO_DURABILITY;
    v->readonly=v->ro_reasons!=0; v->mounted=true;
    /* Before defrag redo, ownership census, orphan reclamation, or any
     * writable admission (also header/lazy/removable/repair mounts). */
    /* Only the removable header path has no windows. No full FAT read or
     * ownership proof is needed to publish a deliberately read-only drive. */
    v->mount_pending=lazy && !preparing && v->type==32 &&
        ((uint64_t)(v->clusters+2)*4>FAT_MOUNT_CENSUS_BYTES || v->sectors>1048576u);
    v->scan_deferred=(preparing && !private) || v->mount_pending;
    v->layout_cluster=v->root;
    v->layout_probe_pending=v->scan_deferred;
    e=v->scan_deferred ? 0 : fat_layout_probe(v);
    if (e<0) { v->mounted=false;return e; }
    if (v->layout_probe_pending) v->readonly=true;
    /* A compaction redo log is replayed before any ownership proof. Header
     * mounts whose proof is deferred (lazy fixed, removable) read no
     * directory here: the census finds the log in bounded turns, and
     * fat_scan looks it up before a deferred full scan (fx-diskmgmt2 mount
     * budget). Until then readers see the pre-compaction chain, whose source
     * payload compaction never overwrites. */
    v->defrag_find=v->scan_deferred;
    v->defrag_find_cluster=v->root;v->defrag_find_sector=0;v->defrag_find_clusters=0;
    e=v->defrag_find ? 0 : defrag_compact_recover(v,false);
    if(e){v->mounted=false;return e;}
    if (v->scan_deferred && v->type!=32) { v->free_unknown=true; v->free_clusters=v->clusters; } /* FAT12/16 keep no free-count hint; bound until counted */
    uint32_t scan_begin=fs_now_ms();
    e=v->scan_deferred ? 0 : scan_volume(v,false,false);
    if (!v->scan_deferred) v->scan_ms=fs_now_ms()-scan_begin;
    if (e && e!=-FS_EUCLEAN) { v->mounted=false; return e; }
    if (v->mount_pending) {
        /* FSInfo is a free-space hint, never mirror/ownership proof. Large
         * fixed volumes stay read-only until the worker proves the same
         * gate as scan_volume, in bounded FAT windows. No mount-time FAT
         * walk and no dirty/repair writes on an unproved volume. */
        v->readonly=true; v->scan_extent=2;
        if (v->free_unknown) v->free_clusters=v->clusters;
        e=census_begin(v);
        if (e) { v->mounted=false; return e; }
        v->census->integrity=true; v->census->agree=true;
        v->census->ownership_first=!!(v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG));
        if (v->census->ownership_first) v->scan_extent=v->clusters+2;
        v->diagnostic="read-only; background integrity check";
        return 0;
    }
    if (v->ro_reasons) v->readonly=true;
    if (v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) {
        context(v,0);fat_revoke_write(v,fat_readonly_reason(v),0);
    }
    if (!v->readonly_reason) v->diagnostic=v->readonly ? "read-only; inspect ro_reasons" : "validated writable mount";
    if (!v->readonly || (wr && !(v->ro_reasons&~(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)))) return fat_enable_write(v);
    return 0;
}
static int mount_with_windows(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev,
                              uint64_t start, uint64_t sectors, bool wr, bool preparing, bool lazy) {
    uint32_t began=fs_now_ms();memset(v,0,sizeof(*v));
    struct fat_prepare_cache *private=alloc_windows(v);
    if (!private) return -FS_ENOMEM;
    int e=mount_volume(v,cache,dev,start,sectors,wr,preparing,lazy,private,0);
    if(e)defrag_redo_forget(v);
    v->prepare_cache=0;
    fs_contig_free(private,sizeof(*private));
    v->mount_ms=fs_now_ms()-began;
    return e;
}
int fat_mount(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors, bool wr) {
    return mount_with_windows(v,cache,dev,start,sectors,wr,false,false);
}
int fat_mount_lazy(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors) {
    return mount_with_windows(v,cache,dev,start,sectors,false,false,true);
}
int fat_prepare(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors) {
    return mount_with_windows(v,cache,dev,start,sectors,false,true,false);
}
int fat_prepare_removable_boot(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors,
                               uint8_t *boot) {
    uint32_t began=fs_now_ms();
    int e=mount_volume(v,cache,dev,start,sectors,false,true,false,0,boot);
    if(e)defrag_redo_forget(v);
    v->mount_ms=fs_now_ms()-began;
    return e;
}
int fat_prepare_removable(struct fat_volume *v, struct block_cache *cache, struct blkdev *dev, uint64_t start, uint64_t sectors) {
    return fat_prepare_removable_boot(v,cache,dev,start,sectors,0);
}
static int repair_volume(struct fat_volume *v) {
    return scan_volume(v,true,false);
}
static int enable_write(struct fat_volume *v) {
    if (!v || !v->mounted) return -FS_EINVAL;
    if (v->layout_recovery) return -FS_EUCLEAN;
    context(v,0);
    int e=(v->preparing || v->dev->logical) ? (v->dev->quarantined ? -FS_EIO : 0) : cache_error(v->cache,v->dev); if (e) return write_error(v,e);
    if (!v->readonly && v->writable_session) return 0;
    if (!blkdev_durable(v->dev)) {
        v->ro_reasons|=FAT_RO_DURABILITY;fat_revoke_write(v,"durability",0);return -FS_EROFS;
    }
    if (v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) return -FS_EROFS;
    if (v->scan_deferred) {
        /* Full ownership even on clean media. No dirty flag/repair write
         * may precede this read-only proof; FSInfo is advisory only. */
        if ((e=fat_scan(v))) return e;
    }
    if (!v->scan_complete || v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) return -FS_EROFS;
    /* Delete, shrink and extension follow allocation links past published
     * EOF. Skip leaves those links intact, so the prefix proof alone cannot
     * authorize writes (a tail can lead into another file's proved data). */
    if (v->skip_recovery && v->unproved_tails) {
        v->readonly=true;
        v->diagnostic="read-only; ScanDisk skipped with unproved file tails";
        /* fx-diskresize: a named cause for the logon/tray "Run ScanDisk
         * now" offer; the next successful admission clears it. */
        if (!v->readonly_reason) v->readonly_reason="unproved_tails";
        return -FS_EROFS;
    }
    if(v->defrag_redo_count && (e=defrag_redo_apply(v)))return e;
    bool recover=(v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG))!=0;
    if (recover && !v->skip_recovery) {
        /* Mark the session dirty before any repair. A second power cut
         * re-enters this same bounded scan; no repair requires a clean flag. */
        if ((e=set_clean(v,false))) return e;
        v->readonly=false;
        e=repair_volume(v);
        if (e) { v->readonly=true;return e; }
        if ((e=set_clean(v,true))) return e;
        v->ro_reasons&=~(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG); v->dirty_recovered=true;
    }
    /* A permitted durability/dirty upgrade starts a new writable session;
     * its later first failure must not inherit the former closed gate. */
    v->readonly_reason=0;v->readonly_file[0]=0;v->readonly_cluster=0;
    v->dirty_preserved=v->skip_recovery && recover;
    v->ro_reasons=0; v->readonly=false; v->writable_session=true;
    if ((e=set_clean(v,false))) return e;
    fault_mark_register(v);
    v->diagnostic=v->dirty_preserved ? "writable; ScanDisk skipped; dirty indication kept" :
        v->dirty_recovered ? "dirty_recovered" : "read gate passed; writable";
    return 0;
}
int fat_enable_write(struct fat_volume *v) {
    if (!v || !v->mounted) return -FS_EINVAL;
    if (v->mount_pending) return -FS_EAGAIN;
    if (!v->readonly && v->writable_session) return 0;
    uint32_t began=fs_now_ms();struct fat_prepare_cache *p=0;
    bool recover=(v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG))!=0;
    bool bounded=v->scan_complete && !v->scan_deferred && (!recover || v->skip_recovery);
    if (!v->prepare_cache && !bounded) {
        p=alloc_windows(v);if (!p) return -FS_ENOMEM;v->prepare_cache=p;
    }
    bool saved=v->bounded_io;v->bounded_io=bounded;
    int e=enable_write(v);v->bounded_io=saved;
    if (p) { v->prepare_cache=0;fs_contig_free(p,sizeof(*p)); }
    v->repair_ms=fs_now_ms()-began;
    if (klog && recover) klog("[storage] repaired logs=%u lost=%u copies=%u dirty=%s elapsed_ms=%u mount_ms=%u error=%d",
        v->repaired_logs,v->repaired_lost,v->repaired_copies,e || v->dirty_preserved ? "retained" : "cleared",v->repair_ms,v->mount_ms,e);
    return e;
}
/* fx-17: active-FAT free count for a removable volume without a trusted
 * FSInfo hint (FAT12/16 always; FAT32 with FSI_Free_Count 0xFFFFFFFF or out
 * of range). The FAT spec: the count "must be computed" when unknown. */
#define FAT_REMOVABLE_CENSUS_BYTES (512u*1024u)
static int census_begin(struct fat_volume *v) {
    struct fat_census *c=fs_contig_alloc(sizeof(*c));
    if (!c) return -FS_ENOMEM;
    memset(c,0,sizeof(*c)); c->sectors=(uint32_t)(((uint64_t)(v->clusters+2)*4+511)/512);
    if (c->sectors>v->fat_sectors) c->sectors=v->fat_sectors;
    c->runs=fs_contig_alloc(64u*512u*2u);
    c->free=fs_contig_alloc(c->sectors); c->dirty=fs_contig_alloc(((size_t)c->sectors+31)/32*4);
    if (!c->free || !c->dirty || !c->runs) {
        if (c->runs) fs_contig_free(c->runs,64u*512u*2u);
        if (c->free) fs_contig_free(c->free,c->sectors);
        if (c->dirty) fs_contig_free(c->dirty,((size_t)c->sectors+31)/32*4);
        fs_contig_free(c,sizeof(*c)); return -FS_ENOMEM;
    }
    memset(c->free,0,c->sectors); memset(c->dirty,0xff,((size_t)c->sectors+31)/32*4);
    if (c->sectors%32) c->dirty[c->sectors/32]=(1u<<(c->sectors%32))-1u; /* no padding bits */
    c->pending=c->sectors;
    c->started_ms=fs_now_ms(); v->census=c;
    return 0;
}
static void background_end(struct fat_volume *);
void fat_census_end(struct fat_volume *v) {
    struct fat_census *c=v ? v->census : 0;
    if (!c) return;
    background_end(v);
    v->census=0;
    fs_contig_free(c->runs,64u*512u*2u);
    fs_contig_free(c->free,c->sectors); fs_contig_free(c->dirty,((size_t)c->sectors+31)/32*4);
    fs_contig_free(c,sizeof(*c));
}
static bool census_take(struct fat_census *c, uint32_t i) {
    uint32_t bit=1u<<(i%32);
    if (!(__atomic_load_n(&c->dirty[i/32],__ATOMIC_ACQUIRE)&bit)) return false;
    __atomic_and_fetch(&c->dirty[i/32],~bit,__ATOMIC_ACQ_REL);
    __atomic_sub_fetch(&c->pending,1,__ATOMIC_RELEASE);
    return true;
}
/* cache_read_run keeps dirty cache hits authoritative and coalesces cold
 * gaps; a cold turn reads one contiguous run from each copy, with no
 * speculative read-ahead and no per-sector mirror seeks. */
static int census_read(struct fat_volume *v,uint64_t sector,unsigned count,void *b) {
    int e=fs_request_check();
    if (v->prepare_cache || v->preparing || v->dev->logical || v->defrag_redo_count) {
        for (unsigned i=0;!e && i<count;i++) e=readsec(v,sector+i,(uint8_t *)b+i*512u);
    } else if (!e) e=cache_read_run(v->cache,v->dev,v->start+sector,count,b);
    if (e==-FS_EQUARANTINED || v->dev->quarantined) {
        v->ro_reasons|=FAT_RO_WRITE_ERROR;fat_revoke_write(v,"device_quarantined",0);
        return -FS_EIO;
    }
    return e;
}
#include "fat_census.inc"
int fat_check_start(struct fat_volume *v) {
    if (!v || !v->mounted || !v->readonly || v->writable_session || v->type!=32) return -FS_EINVAL;
    if (v->census && v->mount_pending) return 0;
    fat_census_end(v);
    int e=census_begin(v);if (e) return e;
    v->mount_pending=v->scan_deferred=true;v->scan_complete=v->scan_fast=false;
    v->scan_passes=v->lost_clusters=0;v->scan_extent=v->clusters+2;
    v->census->integrity=v->census->agree=v->census->ownership_first=true;
    return 0;
}
int fat_census_step(struct fat_volume *v, unsigned budget) {
    struct fat_census *c=v ? v->census : 0;
    if (!v || !v->mounted) return 1;
    if (v->dev->quarantined) return -FS_EIO;
    if (!budget) return 0;
    context(v,0);
    if (budget>64) budget=64;
    if (v->layout_probe_pending) {
        int e=fat_layout_probe_step(v,budget);
        if (e<0) { v->mount_pending=v->scan_deferred=false;fat_census_end(v);v->mounted=false; }
        if (e<=0 || budget<4 || !c) return e<0 ? e : 0;
        /* Finish the ordinary one-sector compaction-log probe in this
         * turn, without counting a FAT window or exceeding the IO budget. */
        budget=1;
    }
    if (!c) return 1;
    if (v->defrag_find) {
        int e=defrag_find_step(v,budget);
        if (e<0) { v->mount_pending=v->scan_deferred=false;fat_census_end(v); }
        return e<0 ? e : 0;
    }
    if (c->background) {
        int e=background_step(v,budget);
        if (e<0) { v->mount_pending=v->scan_deferred=false;fat_census_end(v); }
        return e;
    }
    /* Dirty media needs ownership regardless of mirror agreement. Prove
     * the tree first, then combine mirror/free-space/orphan validation in
     * one FAT stream. FSInfo never bounds that stream. */
    if (c->ownership_first) {
        int e=background_begin(v);
        if (e<0) { v->mount_pending=false;v->scan_deferred=true;fat_census_end(v); }
        return e;
    }
    unsigned count=c->sectors-c->cursor;if (count>budget) count=budget;
    uint32_t first=c->cursor;
    uint64_t base=v->reserved+(uint64_t)v->active_fat*v->fat_sectors;
    bool mirror=c->integrity && v->fats==2 && !(v->ro_reasons&FAT_RO_ACTIVE_ONLY);
    bool needed=false;
    for (unsigned j=0;j<count;j++) if (__atomic_load_n(&c->dirty[(first+j)/32],__ATOMIC_ACQUIRE)&(1u<<((first+j)%32))) needed=true;
    int e=0;
    if (needed) {
        if ((e=census_read(v,base+first,count,c->runs))) return e;
        if (mirror && (e=census_read(v,v->reserved+(uint64_t)v->fat_sectors+first,count,c->runs+64u*512u))) return e;
    }
    for (unsigned j=0;j<count;j++) {
        uint32_t i=first+j;if (!census_take(c,i)) continue;
        const uint8_t *b=c->runs+j*512u,*other=c->runs+(64u+j)*512u;
        unsigned n=0;
        for (unsigned k=0;k<128;k++) {
            uint32_t cl=i*128u+k;
            if (cl>=v->clusters+2) break;
            uint32_t a=fs_rd32(b+k*4)&0x0fffffffu;
            uint32_t second=mirror ? fs_rd32(other+k*4)&0x0fffffffu : a;
            if (cl==1 && c->integrity) { a|=cleanbit(v)|errorbit(v);second|=cleanbit(v)|errorbit(v); }
            if (c->integrity && a!=second) { c->agree=false; if (cl<2) v->ro_reasons|=FAT_RO_COPIES; }
            if (cl<2) continue;
            if (!a && (!c->integrity || !second)) n++;
            if (c->integrity) {
                if ((a || second) && cl+1>v->scan_extent) v->scan_extent=cl+1;
                if (a && !eoc(v,a) && a!=mask(v)-8 && (!valid(v,a) || a==cl)) c->agree=false;
            }
        }
        c->total=c->total-c->free[i]+n;c->free[i]=(uint8_t)n;
    }
    c->cursor=(first+count)%c->sectors;
    if (__atomic_load_n(&c->pending,__ATOMIC_ACQUIRE)) return 0;
    v->free_clusters=c->total;v->free_unknown=false;
    /* vfs-storage-contract.md (fx-17b) completion record; fx-diskmgmt2's
     * resumable census rewrite had dropped it. */
    if (klog) klog("[storage] free_count clusters=%u free=%u elapsed_ms=%u source=background",
                   v->clusters,c->total,fs_now_ms()-c->started_ms);
    if (c->integrity) {
        if (!c->agree || v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG|FAT_RO_CORRUPT|FAT_RO_ACTIVE_ONLY))
            return background_begin(v);
        v->scan_fast=v->scan_complete=true;v->scan_deferred=v->mount_pending=false;
    }
    fat_census_end(v);return 1;
}
/* Free clusters: exact when *known, otherwise an upper bound (the census's
 * counted sectors plus 128 per sector still pending, or the volume's bound
 * when no census runs). fx-sshdisk Part B: "unknown" is never answered as
 * 0 (that refused every update stage on the trial machine). */
uint32_t fat_free_estimate(const struct fat_volume *v, bool *known) {
    const struct fat_census *c=v->census;
    if (known) *known=!v->free_unknown;
    uint32_t held=v->dev->logical || v->preparing ? 0 : cache_pending_frees(v->cache,v->dev,
        v->start+v->reserved+(uint64_t)v->active_fat*v->fat_sectors,v->clusters,v->type);
    if (!v->free_unknown) return v->free_clusters>held ? v->free_clusters-held : 0;
    if (!c) return v->free_clusters>held ? v->free_clusters-held : 0;
    uint64_t free=0;
    for (uint32_t i=0;i<c->sectors;i++) {
        bool pending=(__atomic_load_n(&c->dirty[i/32],__ATOMIC_ACQUIRE)>>(i%32))&1u;
        free+=pending ? 128u : c->free[i];
    }
    if (free>v->clusters) free=v->clusters;
    return free>held ? (uint32_t)free-held : 0;
}

static int census_free(struct fat_volume *v) {
    uint32_t free=0, first=0;
    for (uint32_t c=2;c<v->clusters+2;c++) {
        if (!(c&127)) fs_service();
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return e;
        if (!n) { free++; if (!first) first=c; }
    }
    v->free_clusters=free; v->next_free=first ? first : 2; v->free_unknown=false;
    return 0;
}
/* fx-17b: a volume left read-only (write-protected, durability, metadata
 * reasons) still reports its free space: small FATs are counted now, a
 * large FAT32 in the background like a writable one. */
/* fx-t23logs D3 (lead decision 2026-11-22): Windows 98 trusts a FAT32
 * volume whose last session ended cleanly. Its loader and IO.SYS check FAT[1]
 * (ClnShutBitMask, HrdErrBitMask; fatgen103 "FAT32 FAT entry 1") and run
 * ScanDisk only when a bit says the volume was not shut down properly or saw
 * a hard error (Windows 98 Resource Kit ch. 10, "How Win.com Determines
 * Improper Shutdown"; our loader's autoscan_check does the same); the free
 * count is FSInfo's FSI_Free_Count, computed only when it reads 0xFFFFFFFF
 * (fatgen103 "FAT32 FSInfo Sector Structure"). Before, every lazy mount of a
 * large FAT32 (fx-diskresize, img35) kept the volume read-only behind a full
 * read-only integrity census of both FATs: on the trial machine's 59 GB C:
 * (15.6 M clusters) 7.6 s before the boot services on every clean start,
 * announced as "ScanDisk has finished checking drive C:" (boots 57-59).
 * A clean lazy mount (no reason but the read-only request; no census step
 * taken; no ownership walk owed) finishes the two root-directory probes the
 * census would take first (native layout markers, an interrupted
 * compaction's redo log) and is then complete as the small-volume fast path
 * is (scan_fast: ownership is not proved, so defragmentation, conversion and
 * an explicit ScanDisk still prove it first). An unknown FSInfo count is
 * counted in the background once the volume is writable (fx-sshdisk Part B,
 * storage_enable_write). A dirty or hard-error volume, mirrored FATs whose
 * reserved entries differ, an active-FAT-only volume or a found redo log keep
 * the census. Returns true when the volume was trusted. */
bool fat_trust_clean(struct fat_volume *v)
{
    struct fat_census *c=v ? v->census : 0;
    if (!c || !v->mounted || !v->mount_pending || v->type!=32 || c->ownership_first || c->background ||
        c->cursor || c->pending!=c->sectors || !c->integrity || v->layout_recovery ||
        (v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_WRITE_PROTECTED))) return false;
    int e=0;
    while (v->layout_probe_pending && !(e=fat_layout_probe_step(v,64))) ;
    if (e<0) return false;   /* layout_recovery is sticky: the census step meets it again */
    while (v->defrag_find && !(e=defrag_find_step(v,64))) ;
    /* As fat_census_step: an untrusted redo log fails closed (read-only, no proof). */
    if (e<0) { v->mount_pending=v->scan_deferred=false; fat_census_end(v); return false; }
    if (v->defrag_find || v->defrag_redo_count) return false;   /* a redo log: the census proves the volume */
    fat_census_end(v);
    v->mount_pending=v->scan_deferred=false;
    v->scan_fast=v->scan_complete=true;
    v->scan_passes=v->lost_clusters=0;
    v->scan_extent=v->clusters+2;   /* not measured: every cluster may be in use */
    v->diagnostic="clean shutdown; FSInfo trusted";
    if (klog) klog("[storage] clean_mount clusters=%u free=%u source=%s",
                   v->clusters,v->free_clusters,v->free_unknown ? "counting" : "fsinfo");
    return true;
}
int fat_census_start(struct fat_volume *v) {
    if (!v || !v->mounted || !v->free_unknown || v->census) return 0;
    context(v,0);
    if (v->type==32 && (uint64_t)(v->clusters+2)*4>FAT_REMOVABLE_CENSUS_BYTES) {
        int e=census_begin(v); if (e) return e;
        v->free_clusters=v->clusters; return 0;
    }
    return census_free(v);
}
/* fx-17: removable FAT is made writable the way Windows 98 VFAT and Linux
 * vfat mount it: no ownership scan at insertion (F1-74's deferred proof is
 * superseded for removable media, see vfs-storage-contract.md "fx-17").
 * The allocator only takes clusters whose active-FAT entry is zero, so a
 * medium left dirty (lost clusters at worst under this driver's publication
 * order) stays safe to write; its dirty/error indication is preserved for an
 * explicit check. Write protection, unqualified durability, divergent or
 * corrupt metadata and DMF disks keep the volume read-only. */
int fat_enable_write_removable(struct fat_volume *v) {
    if (!v || !v->mounted) return -FS_EINVAL;
    if (v->layout_recovery) return -FS_EUCLEAN;
    if (!v->layout_checked) { int e=fat_layout_probe(v);if (e) return e; }
    if (!v->readonly && v->writable_session) return 0;
    if (!v->scan_deferred) return fat_enable_write(v);
    context(v,0);
    int e=v->dev->logical ? 0 : cache_error(v->cache,v->dev); if (e) return write_error(v,e);
    if (!v->dev->write) {
        v->ro_reasons|=FAT_RO_WRITE_PROTECTED; fat_revoke_write(v,"write_protected",0); return -FS_EROFS;
    }
    if (!blkdev_durable(v->dev)) {
        v->ro_reasons|=FAT_RO_DURABILITY; fat_revoke_write(v,"durability",0); return -FS_EROFS;
    }
    if (v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DIRTY|FAT_RO_IO_FLAG)) return -FS_EROFS;
    /* The header mount deferred the compaction redo-log lookup. Resolve it
     * and replay a committed redo before the first write of this session:
     * writing on the pre-compaction chain would leave a stale redo log. */
    if ((e=defrag_namespace_ready(v))) return e;
    if (v->defrag_redo_count && (e=defrag_redo_apply(v))) return e;
    /* Without a trusted free count, count the active FAT now when that is
     * cheap (FAT12/16 and small FAT32: at most FAT_REMOVABLE_CENSUS_BYTES).
     * A large FAT32 whose FSInfo says "unknown" (not written by Windows or
     * mkfs.fat) stays read-only until the explicit full upgrade: counting
     * megabytes of FAT under the drive reservation would stall its readers. */
    uint32_t began=fs_now_ms();
    if (v->free_unknown && v->type==32 && (uint64_t)(v->clusters+2)*4>FAT_REMOVABLE_CENSUS_BYTES) {
        /* fx-17b: a large FAT32 whose FSInfo says "unknown" is writable at
         * once; the storage writer counts its FAT in the background. Until
         * then allocation scans from the FSInfo next-free hint and the free
         * count is only a bound (Windows 98 keeps FSI_Free_Count unknown
         * until it recomputes it; FAT spec: 0xFFFFFFFF "must be computed"). */
        if ((e=census_begin(v))) { fat_revoke_write(v,"free_count_unknown",0); return e; }
        v->free_clusters=v->clusters;
    } else if (v->free_unknown && (e=census_free(v))) { v->repair_ms=fs_now_ms()-began; return e; }
    bool dirty=(v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG))!=0;
    v->readonly_reason=0;v->readonly_file[0]=0;v->readonly_cluster=0;
    v->ro_reasons=0; v->readonly=false; v->writable_session=true;
    v->removable_trusted=true; v->dirty_preserved=dirty;
    /* A clean medium is marked in use, so removal without Safely Remove is
     * detectable at the next insertion (FAT spec ClnShutBitMask). */
    if (!dirty && (e=set_clean(v,false))) { v->repair_ms=fs_now_ms()-began; return e; }
    fault_mark_register(v);
    v->repair_ms=fs_now_ms()-began;
    v->diagnostic=dirty ? "removable writable; dirty indication kept" : "removable writable";
    return 0;
}
int fat_consistent(struct fat_volume *v) {
    if (!v->mounted) return -FS_EINVAL;
    int e=v->dev->logical ? 0 : cache_error(v->cache,v->dev); if (e) return write_error(v,e);
    if (v->readonly) return v->writable_session ? -FS_EROFS : 0;
    return barrier_result(v,barrier(v));
}
int fat_commit(struct fat_volume *v) {
    int committed=fat_consistent(v);
    if (v->readonly) return committed;
    if (!committed && v->dev->logical && v->logical_commit) {
        committed=v->io_window && !v->preparing ?
            v->io_window(v->io_window_ctx,v,false,v->logical_commit,v->logical_commit_ctx) :
            v->logical_commit(v->logical_commit_ctx);
        return write_error(v,committed);
    }
    return barrier_result(v,committed);
}
int fat_prepare_unmount(struct fat_volume *v) {
    if (!v->mounted) return 0;
    /* Only a quiesced private logical close spends a fixed journal promise.
     * A physical detach may be retried after ordinary filesystem use. */
    if (!v->dev->logical) v->unmount_phase=0;
    int e;
    if (!v->unmount_phase) {
        /* An interrupted committed rename owns this view until replay is
         * durable. A failed/cancelled unmount must retain its overlay. */
        if (v->writable_session && v->defrag_redo_count && (e=defrag_redo_apply(v))) return e;
        /* Ordinary mirror repair still owns ordinary admission. It must
         * not consume either of the two promised clean-flag records. */
        e=0;
        if (!v->readonly) { e=finish_mirrors(v); if (!e) e=finish_delete(v); }
        if (!e) e=fat_commit(v);
        if (e) return e;
        v->unmount_phase=1;
        fat_census_end(v);
    }
    e=logical_admit(v,0); if (e) return e;
    if (v->writable_session && !v->readonly && cleanbit(v) && !v->dirty_preserved) {
        while (v->unmount_phase<=v->fats) {
            if ((e=set_clean_copy(v,v->unmount_phase-1,true))) return e;
            v->unmount_phase++;
        }
    }
    return 0;
}
void fat_commit_unmount(struct fat_volume *v) {
    if (!v->mounted) return;
    /* A later device flush or another unit can still refuse preparation.
     * Keep this session's write-fault policy and recovery view until commit. */
    if (!v->dev->logical && !v->preparing) (void)cache_fault_mark(v->cache,v->dev,0);
    defrag_redo_forget(v);
    v->mounted=false;
}
int fat_unmount(struct fat_volume *v) {
    int e=fat_prepare_unmount(v);
    if (!e) fat_commit_unmount(v);
    return e;
}

/* Reserved publication is the only transaction path into the shared cache.
 * In particular, neither cache_group_begin nor cache_write runs under the
 * caller's short namespace turn. Each completed image remains pinned until
 * its durable barrier, including repeated versions of one FAT sector. */
/* Namespace held (from resume). Other writers may have published while this
 * transaction waited: adopt their sequence and counters, keep our pending
 * free-count change. Our next step reads every shared sector afresh. */
static void transaction_rebase(struct fat_transaction *t) {
    struct fat_volume *v=&t->view;
    int64_t pending=(int64_t)v->free_clusters-(int64_t)t->free_synced;
    t->sequence=t->source->mutation_sequence;
    v->free_clusters=(uint32_t)((int64_t)t->source->free_clusters+pending);
    t->free_synced=t->source->free_clusters;
    /* fx-fatscan: adopt the volume's hint unless our own allocations moved
     * ours since the last exchange; then keep the further of the two. A
     * writer that waited with clusters claimed never restores a hint behind
     * what others allocated meanwhile. The allocator re-checks the FAT and
     * the in-flight claims anyway. */
    v->next_free=v->next_free==t->hint_synced ? t->source->next_free :
        hint_further(v,t->hint_synced,t->source->next_free,v->next_free);
    t->hint_synced=t->source->next_free; /* ours, if further, is still to publish */
    /* Our target can only change behind our identity claim through a
     * legacy (unclaimed) caller: stop before publishing anything more. */
    if (t->target_initialized && t->target && t->meta) {
        const struct fat_entry *old=&t->meta->original, *now=t->target;
        if (now->parent!=old->parent || now->index!=old->index || now->first!=old->first ||
            now->size!=old->size || now->chain_generation!=old->chain_generation) t->error=-FS_EAGAIN;
    }
}
/* fx-fatchain round 2: never inside a nosuspend window (writesec's chunk
 * publication before a shared image, fat_bytes' read-modify-write and split
 * reads), whichever call site asks: the caller holds bytes read under the
 * turn. Callers that suspend use the result to resume (suspended). */
static bool transaction_suspend(struct fat_transaction *t) {
    if (t->nosuspend || !t->suspendable || !t->guard.suspend || !t->guard.resume) return false;
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD); /* fx-q3io */
    t->guard.suspend(t->guard.ctx);
    cost_switch(cost,phase); return true;
}
static void transaction_resume(struct fat_transaction *t) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD);
    t->guard.resume(t->guard.ctx); transaction_rebase(t); t->guard.leave(t->guard.ctx);
    cost_switch(cost,phase);
}
static bool transaction_try_resume(struct fat_transaction *t) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD);
    bool resumed=t->guard.try_resume(t->guard.ctx);
    if (resumed) { transaction_rebase(t); t->guard.leave(t->guard.ctx); }
    cost_switch(cost,phase); return resumed;
}
/* Pinned bytes (snap) may include other writers' entries published while
 * this transaction waited without the turn. Keep every nibble we changed
 * relative to base (our own entries and claimed clusters only), take the
 * rest from snap. The FAT32 FSInfo hints are regenerated from the rebased
 * view. Fill (owned data) sectors are exclusive and need no merge. */
static void transaction_merge(struct fat_volume *v) {
    struct fat_transaction *t=v->transaction;
    for (unsigned i=0;i<t->count;i++) if (!(t->fill&(1u<<i))) {
        uint8_t *img=tx_image(t,i), *base=tx_base(t,i); const uint8_t *cur=tx_snap(t,i);
        for (unsigned k=0;k<512;k++) {
            uint8_t m=img[k]^base[k];
            uint8_t ours=(uint8_t)((m&0xf0 ? 0xf0 : 0)|(m&0x0f ? 0x0f : 0));
            img[k]=(uint8_t)((img[k]&ours)|(cur[k]&(uint8_t)~ours));
        }
        memcpy(base,cur,512);
        if (v->type==32 && v->fsinfo && t->sectors[i]==v->fsinfo) { fs_wr32(img+488,t->source->free_unknown ? 0xffffffffu : v->free_clusters); fs_wr32(img+492,v->next_free); }
    }
}
static int transaction_durable(struct fat_volume *v) {
    struct fat_transaction *t=v->transaction;
    int e=cache_barrier_record(v->cache,v->dev,&v->completion);
    /* fx-dosclose round 2: the frontier was finished after a recorded write
     * fault (hard-error mark durable, failed sectors abandoned): ordering
     * proceeds; the loss is reported to its owners at close. */
    if (e && v->completion.recorded && v->completion.error==e && !t->strict_durability) e=0;
    if (!e) {
        t->dependency=t->last_published; t->durable_group=v->publication_group;
        t->undurable=false; t->open_group=0;
    } else if (fs_error_device(e)) {
        if (e==-FS_EROFS) (void)write_error(v,e);
        else {
            v->ro_reasons|=FAT_RO_WRITE_ERROR;
            fat_revoke_write(v,"transaction_durability",0);
        }
    }
    if (v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,e ? 'E' : 'B',e);
    return e;
}
/* Runs only after leaving the publication guard. Unlike writer_busy and
 * vfs_hold_long, this names a retry loop inside one writer pass with no
 * long-lived drive reservation (T23 56e58374). One record per 2 s. */
static void transaction_retry_record(struct fat_transaction *t,const char *phase,
                                     uint32_t start,uint32_t *reported,unsigned *attempts) {
    (*attempts)++;
    uint32_t now=fs_now_ms();
    if ((uint32_t)(now-*reported)<2000) return;
    *reported=now;
    struct fs_task_identity task=fs_request_identity(fs_request_current());
    static const char *const names[]={"create","write","log_write","commit","remove","rename",
        "lookup","publish","extend","replace","truncate","reserve","next","metadata","label"};
    const char *op=(unsigned)t->op<sizeof(names)/sizeof(*names) ? names[t->op] : "unknown";
    if (klog) klog("[storage] publication_retry task=%s#%u op=%s phase=%s attempts=%u elapsed_ms=%u generation=%u",
        task.name,task.id,op,phase,*attempts,now-start,t->generation);
}
/* Called only under the source guard, for a cache publication or a retained
 * committed redo. Both make the same complete namespace visible. */
static void transaction_visible(struct fat_transaction *t) {
    if (t->visible_pending && t->target) {
        *t->target=t->meta->visible; t->meta->original=t->meta->visible; t->target_initialized=true;
        if ((t->op==FAT_TX_RENAME || t->op==FAT_TX_RENAME_REPLACE) && t->source->identity_changed) {
            t->source->identity_changed(t->source->identity_ctx,t->source,&t->entry,&t->meta->visible,FAT_ID_RENAME);
            t->rename_notified=true;
        }
        if (t->on_visible) t->on_visible(t->visible_ctx,&t->meta->visible);
        t->visible_pending=false;
    }
    if (t->unlink_pending) {
        bool replacement=t->unlink_replacement;
        struct fat_entry *target=replacement ? t->replacement_target : t->target;
        if (target) target->index=UINT32_MAX;
        if (!replacement) t->meta->original.index=UINT32_MAX;
        if (t->source->identity_changed) t->source->identity_changed(t->source->identity_ctx,t->source,&t->meta->unlink_entry,0,FAT_ID_UNLINK);
        if (t->on_unlinked) t->on_unlinked(t->visible_ctx,replacement);
        t->unlink_pending=false; t->unlink_notified=true;
    }
}
/* durable: a real barrier() (a C2 boundary) publishes what is buffered,
 * then waits for durability outside the guard. !durable: the 16-sector
 * overflow inside one C2 group publishes only, in the group's open cache
 * group, so write-back merges the group again. */
static int transaction_publish_images(struct fat_volume *v, bool durable) {
    struct fat_transaction *t=v->transaction;
    if (t->error) return t->error;
    if (!t->count) {
        if (!durable || !t->undurable) return 0;
        bool suspended=transaction_suspend(t);
        int e=transaction_durable(v);
        if (suspended) transaction_resume(t);
        if (!e) v->publication_pending=false;
        return write_error(v,e);
    }
    struct cache_reserve_sector set[FAT_TX_SECTORS];
    struct cache_image images[FAT_TX_SECTORS];
    /* A data transaction whose every shared image has its base waits for
     * slots, credits, readers or another writer's barrier without the turn,
     * then merges its own nibbles onto what is pinned (f1-89 A1 item 4).
     * merging: all bases valid, so every pinned snapshot is merged (a no-op
     * when nothing changed). suspending: the turn may be given up, never
     * inside a nosuspend window (writesec's chunk publication before a
     * shared image arrives, fx-fatchain); transaction_suspend refuses it
     * too, and the flag gates every suspend/resume pair below. Held, the
     * reservation waits as the non-merging and contended cases do. */
    uint16_t all=(uint16_t)((1u<<t->count)-1u);
    bool merging=(uint16_t)(t->based|t->fill)==all;
    bool suspending=merging && !t->nosuspend && t->suspendable && t->guard.suspend && t->guard.resume && t->guard.try_resume;
    unsigned contended=0; /* resume attempts lost to another writer */
    uint32_t retry_start=fs_now_ms(),retry_reported=retry_start; unsigned retry_attempts=0;
    for (unsigned i=0;i<t->count;i++) {
        bool fill=(t->fill&(1u<<i))!=0;
        set[i]=(struct cache_reserve_sector){v->start+t->sectors[i],merging && !fill ? tx_snap(t,i) : 0,fill ? tx_image(t,i) : 0};
        images[i]=(struct cache_image){i,tx_image(t,i)};
    }
retry:
    ; struct cache_reservation reservation;
    if (suspending) transaction_suspend(t);
    int e=v->write_behind ? cache_reserve_ordered(v->cache,v->dev,set,t->count,&reservation,write_stage(v)) :
        cache_reserve(v->cache,v->dev,set,t->count,&reservation);
    if (suspending) {
        /* Never wait for the turn while holding pins (the holder may need
         * them): give the reservation up, wait holding nothing, retry. After
         * a few losses reserve under the turn; pin holders never wait for it. */
        if (!e && !transaction_try_resume(t)) {
            cache_release(&reservation); transaction_resume(t);
            if (t->error) return t->error;
            if (++contended>=4) suspending=false;
            goto retry;
        }
        if (e) transaction_resume(t);
    }
    if (!e && t->error) { cache_release(&reservation); return t->error; }
    if (e) return e;
    if (merging) transaction_merge(v);
    reservation.group_hint=t->open_group;
    reservation.metadata=t->metadata;   /* fx-dosclose round 3 */
    if (!v->write_behind) reservation.ordered_stage=0;
    for (;;) {
        e=transaction_enter(t);
        if (e==-FS_EBUSY) {
            cache_release(&reservation);
            transaction_retry_record(t,"guard",retry_start,&retry_reported,&retry_attempts);
            if ((e=fs_request_check())) return e;
            if (suspending) transaction_suspend(t);
            if (t->guard.wait) e=t->guard.wait(t->guard.ctx);
            else fs_service();
            if (suspending) transaction_resume(t);
            if (e) return e;
            if (t->error) return t->error;
            goto retry;
        }
        if (e) break;
        if (t->source->mutation_sequence==UINT64_MAX || t->source->publication_count==UINT64_MAX ||
            (t->source->publication_count && t->source->publication_generation!=t->generation)) {
            t->guard.leave(t->guard.ctx); e=-FS_EIO; break;
        }
        if (t->visible_pending && t->target_initialized && t->target) {
            const struct fat_entry *old=&t->meta->original, *now=t->target;
            if (now->parent!=old->parent || now->index!=old->index || now->first!=old->first ||
                now->size!=old->size || now->chain_generation!=old->chain_generation) {
                t->guard.leave(t->guard.ctx); e=-FS_EAGAIN; break;
            }
        }
        e=cache_publish(&reservation,images,t->count,t->dependency);
        if (!e && t->data_only) {
            /* Owned DATA sectors only: no metadata changed, so neither the
             * sequence nor the (possibly stale) view counters are published. */
            v->publication_group=++t->source->publication_count;
            v->publication_frontier=reservation.group;
            t->source->publication_frontier=reservation.group;
            t->source->publication_generation=t->generation;
            if (v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,'G',0);
        } else if (!e) {
            t->sequence=++t->source->mutation_sequence;
            for (unsigned k=0;k<t->count;k++) census_mark(t->source,t->sectors[k]);
            /* Publish only this transaction's own change of the free count. */
            int64_t delta=(int64_t)v->free_clusters-(int64_t)t->free_synced;
            if (delta<0) {
                uint32_t used=(uint32_t)-delta;
                if (used>t->meta->claim_pending) used=t->meta->claim_pending;
                t->source->capacity_reserved-=used; t->meta->claim_pending-=used;
                t->meta->claim_credit-=used<t->meta->claim_credit ? used : t->meta->claim_credit;
            }
            t->source->free_clusters=(uint32_t)((int64_t)t->source->free_clusters+delta);
            v->free_clusters=t->source->free_clusters; t->free_synced=v->free_clusters;
            if (v->next_free!=t->hint_synced) /* fx-fatscan: only a hint we moved */
                t->source->next_free=hint_further(v,t->hint_synced,t->source->next_free,v->next_free);
            v->next_free=t->hint_synced=t->source->next_free;
            v->publication_group=++t->source->publication_count;
            v->publication_frontier=reservation.group;
            t->source->publication_frontier=reservation.group;
            t->source->publication_generation=t->generation;
            transaction_visible(t);
            if (v->publication_observer) v->publication_observer(v->publication_ctx,v->publication_group,v->publication_stage,'G',0);
        }
        t->guard.leave(t->guard.ctx);
        if (e!=-FS_EAGAIN) break;
        transaction_retry_record(t,"cache",retry_start,&retry_reported,&retry_attempts);
        /* Our slots are pinned: their bytes cannot change while we wait. */
        if (suspending) transaction_suspend(t);
        e=cache_reservation_wait(&reservation);
        if (suspending && !transaction_try_resume(t)) {
            cache_release(&reservation); transaction_resume(t);
            if (!e) e=t->error;
            if (e) return write_error(v,e);
            if (++contended>=4) suspending=false;
            goto retry;
        }
        if (!e && t->error) e=t->error;
        if (e) break;
        if (merging) transaction_merge(v); /* FSInfo hints after a rebase */
    }
    bool suspended=false;
    if (!e) {
        t->open_group=reservation.group; t->last_published=reservation.published; t->undurable=true;
        /* The durability wait runs without the writer turn (item 4); our
         * pins are released before the turn is taken back. */
        if (durable) { suspended=transaction_suspend(t); e=transaction_durable(v); }
    }
    cache_release(&reservation);
    if (suspended) transaction_resume(t);
    if (!e) { t->count=0; t->fill=0; t->based=0; t->metadata=0; if (durable) v->publication_pending=false; }
    return write_error(v,e);
}
/* fx-q3io: a publication's reservation, merge and cache publication are
 * PUBLISH; its durability wait charges BARRIER (cache_barrier_record). */
static int transaction_publish(struct fat_volume *v, bool durable) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_PUBLISH);
    if (cost && !durable) cost->publishes++;
    int e=transaction_publish_images(v,durable);
    cost_switch(cost,phase); return e;
}
static int lookup_dependency(struct fat_volume *v, const struct fat_transaction_args *a) {
    if (!a->depend || a->depend_index==UINT32_MAX) return 0;
    uint8_t b[32]; int e=dir_read(v,a->depend_parent,a->depend_index,b); if (e) return e;
    uint32_t first=fs_rd16(b+26); if (v->type==32) first|=(uint32_t)fs_rd16(b+20)<<16;
    if (!b[0] || b[0]==0xe5 || b[11]==15 || !(b[11]&FAT_ATTR_DIR) || first!=a->directory) return -FS_EAGAIN;
    return 0;
}
/* Under the retirement guard no publication can run: a lookup whose every
 * read still matches the resident bytes is equivalent to one performed now.
 * A sector no longer resident cannot be compared and counts as changed. */
static bool reads_current(struct fat_transaction *t) {
    if (t->read_overflow) return false;
    uint8_t now[512];
    for (unsigned i=0;i<t->read_count;i++) {
        if (cache_peek(t->source->cache,t->source->dev,t->source->start+t->read_sectors[i],now)) return false;
        if (memcmp(now,read_copy(t,i),512)) return false;
    }
    return true;
}
/* f1-93b: the work bound of a cache-only section. Counted only once the
 * step has read its first directory sector, so a section always settles at
 * least the entry it resumed at (at most 21 slots, 3 sectors) before it
 * stops: no livelock, whatever the bound. */
static int cache_charge(struct fat_volume *v, unsigned units) {
    if (!v->cache_progress) return 0;
    v->cache_work+=units;
    if (v->cache_work<=FAT_CACHED_BUDGET) return 0;
    if (v->cache_miss==UINT64_MAX) v->cache_miss=FAT_CACHE_YIELD;
    return -FS_EAGAIN;
}
static __attribute__((noinline)) int dir_cached(struct fat_volume *v, uint32_t dir, const char *name, uint32_t *cursor,
                                                struct fat_entry *e, bool labels, struct fat_dir_hint *hint) {
    struct dir_walk w; walk_begin(&w,v,dir,hint);
    uint32_t at=*cursor, settled=at; int r;
    for (;;) {
        r=next_entry(v,dir,&at,e,name ? false : labels,&w,&settled);
        if (r || !name || path_equal(name,e->name) || path_equal(name,e->alias)) break;
        /* A decoded entry (LFN to UTF-8, name compare) costs as a sector. */
        if ((r=cache_charge(v,2))) { settled=at; break; }
    }
    *cursor=v->cache_miss==UINT64_MAX ? at : settled;
    walk_end(&w,v,*cursor);
    return r;
}
int fat_dir_cached(struct fat_volume *v, uint32_t dir, const char *name, uint32_t *cursor,
                   struct fat_entry *e, bool labels, struct fat_dir_hint *hint, uint64_t *miss) {
    if (name) context(v,name);
    v->cache_only=true; v->cache_miss=UINT64_MAX; v->cache_work=0; v->cache_progress=false;
    int r=dir_cached(v,dir,name,cursor,e,labels,hint);
    v->cache_only=v->cache_progress=false; *miss=v->cache_miss;
    return *miss==UINT64_MAX ? r : -FS_EAGAIN;
}
/* f1-93b: the FAT link of cluster c from a resident FAT sector, if any (a
 * warm prefetch decision only: no device read, no guard). */
static bool link_resident(const struct fat_volume *v, uint32_t c, uint32_t *next) {
    if (v->type!=16 && v->type!=32) return false;
    uint32_t off=c*(v->type/8u);
    uint64_t s=v->reserved+(uint64_t)v->active_fat*v->fat_sectors+off/512;
    uint8_t b[512];
    if (cache_peek(v->cache,v->dev,v->start+s,b)) return false;
    *next=v->type==32 ? fs_rd32(b+off%512)&0x0fffffffu : fs_rd16(b+off%512);
    return true;
}
int fat_warm(const struct fat_volume *v, uint64_t s) {
    if (!v->dev || v->dev->logical) return 0;
    if (s>=v->sectors) return -FS_EINVAL;
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
    if (file_read_cancelled && file_read_cancelled()) return -4; /* EINTR, before issuance */
    unsigned n=readahead_count(v,s);
    if (v->type && v->spc && s>=v->data_sector) {
        /* A directory's next cluster, when it is the adjacent one. */
        uint32_t c=(uint32_t)((s-v->data_sector)/v->spc)+2, next;
        while (n+v->spc<=BLKDEV_READ_SECTORS && s+n+v->spc<=v->sectors && c+1<v->clusters+2 &&
               link_resident(v,c,&next) && next==c+1) { n+=v->spc; c=next; }
    }
    uint8_t b[512];
    int e=cache_read_ahead(v->cache,v->dev,v->start+s,n,b);
    return e==-FS_EQUARANTINED ? -FS_EIO : e;
}
int fat_chain_clusters(struct fat_volume *v, struct fat_chain_walk *w, bool cached, uint64_t *miss) {
    uint8_t b[512]; uint64_t loaded=UINT64_MAX; unsigned visited=0; int e=0;
    uint32_t c=w->cluster;
    *miss=UINT64_MAX;
    if (cached) { v->cache_only=true; v->cache_miss=UINT64_MAX; v->cache_work=0; v->cache_progress=false; }
    while (c) {
        if (!valid(v,c) || w->count>=v->clusters) { e=-FS_EIO; break; }
        /* As get_copy: 128 decodes per checkpoint. f1-93b: a cached section
         * (guard held) is bounded by FAT_CHAIN_CACHED_SECTORS instead and
         * never reaches a preemption point. */
        if (!cached && !(w->count & 127u)) fs_service();
        uint32_t off=offset(v,c), next;
        if (v->type==12 && off%512==511) {
            if ((e=fat_get_cluster(v,c,&next))) break; /* entry spans two sectors */
        } else {
            uint64_t s=v->reserved+(uint64_t)v->active_fat*v->fat_sectors+off/512;
            if (s!=loaded) {
                if (visited==(cached ? FAT_CHAIN_CACHED_SECTORS : FAT_CHAIN_SECTORS)) { e=-FS_EAGAIN; break; } /* yield */
                if ((e=readsec(v,s,b))) break;
                loaded=s; visited++;
            }
            uint32_t x=v->type==32 ? fs_rd32(b+off%512) : fs_rd16(b+off%512);
            if (v->type==12 && (c&1)) x>>=4;
            next=x&mask(v);
            fs_read_chain_step();
        }
        w->count++;
        if (eoc(v,next)) { c=0; break; }
        if (!next) { e=-FS_EIO; break; }
        c=next;
    }
    if (cached) {
        v->cache_only=false;
        if (e==-FS_EAGAIN && v->cache_miss!=UINT64_MAX) *miss=v->cache_miss;
    }
    w->cluster=c;
    return e;
}
static int transaction_run(struct fat_volume *, const struct fat_transaction_args *, const struct fat_transaction_guard *);
/* fx-q3io: setup, guards and retirement are TX; the operation's own phases
 * (write_span, publications, barriers) nest inside it. */
int fat_transaction_run(struct fat_volume *source, const struct fat_transaction_args *a,
                         const struct fat_transaction_guard *guard) {
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_TX);
    if (cost) cost->tx++;
    int e=transaction_run(source,a,guard);
    cost_switch(cost,phase); return e;
}
static int transaction_run(struct fat_volume *source, const struct fat_transaction_args *a,
                           const struct fat_transaction_guard *guard) {
    if (!source || !a || !guard || !guard->enter || !guard->leave || !guard->retire || source->dev->logical) return -FS_EOPNOTSUPP;
    bool mutation=a->op!=FAT_TX_LOOKUP && a->op!=FAT_TX_NEXT && a->op!=FAT_TX_COMMIT;
    struct fat_transaction *t=transaction_alloc(mutation,a->reserve);
    if (!t) return -FS_ENOMEM;
    t->source=source; t->guard=*guard;
    t->op=a->op;
    if (t->meta) t->meta->capacity_claim=a->capacity_claim;
    t->read_data=a->read_data; t->read_data_ctx=a->read_data_ctx;
    t->cluster_limit=a->read_data ? FAT_JOURNAL_CLUSTERS : FAT_TX_CLUSTERS;
    int e;
    struct cost_probe *cost=fs_cost(); uint8_t phase=cost_switch(cost,COST_GUARD); /* fx-q3io */
    while ((e=guard->enter(guard->ctx))==-FS_EBUSY) {
        if ((e=fs_request_check())) break;
        if (guard->wait) { if ((e=guard->wait(guard->ctx))) break; }
        else fs_service();
    }
    cost_switch(cost,phase);
    if (e) { transaction_free(t); return e; }
    bool lookup=a->op==FAT_TX_LOOKUP || a->op==FAT_TX_NEXT, data_only=a->op==FAT_TX_LOG_WRITE;
    /* A lookup has read nothing yet: it simply starts from this snapshot. */
    if (a->op!=FAT_TX_COMMIT && !lookup && !data_only && source->mutation_sequence!=a->sequence) {
        guard->leave(guard->ctx); transaction_free(t); return -FS_EAGAIN;
    }
    t->view=*source; t->view.transaction=t; t->view.prepare_cache=0;
    t->view.publication_pending=false;
    /* Ordinary filesystem operations accept owned cache state. Maintenance,
     * journal/log publication and explicit commit retain their own fences. */
    t->view.write_behind=lazy_allowed(source) && (a->op==FAT_TX_CREATE || a->op==FAT_TX_WRITE ||
        a->op==FAT_TX_EXTEND || a->op==FAT_TX_TRUNCATE || a->op==FAT_TX_REMOVE ||
        a->op==FAT_TX_RENAME || a->op==FAT_TX_RENAME_REPLACE || a->op==FAT_TX_SET_METADATA || a->op==FAT_TX_SET_LABEL ||
        (a->op==FAT_TX_RESERVE && a->flag)); /* fx-pagergrow: the pagefile commits per extent */
    t->sequence=source->mutation_sequence; t->generation=source->dev->media_generation;
    t->read_only=a->op==FAT_TX_LOOKUP || a->op==FAT_TX_NEXT || a->op==FAT_TX_COMMIT;
    t->free_synced=source->free_clusters; t->hint_synced=source->next_free;
    t->suspendable=a->op==FAT_TX_WRITE || a->op==FAT_TX_EXTEND || a->op==FAT_TX_RESERVE ||
        a->op==FAT_TX_TRUNCATE || a->op==FAT_TX_PUBLISH || a->op==FAT_TX_SET_METADATA;
    t->data_only=data_only;
    t->buffered=data_only && a->flag;
    if (a->entry && a->op!=FAT_TX_CREATE && a->op!=FAT_TX_LOOKUP && a->op!=FAT_TX_NEXT) t->entry=*a->entry;
    t->target=a->entry; if (t->meta) t->meta->original=t->entry;
    t->target_initialized=a->op!=FAT_TX_CREATE && a->op!=FAT_TX_LOOKUP && a->op!=FAT_TX_NEXT;
    t->on_visible=a->visible; t->visible_ctx=a->visible_ctx;
    t->on_unlinked=a->unlinked; t->replacement_target=a->replacement;
    if (a->replacement && t->meta) t->meta->replacement=*a->replacement;
    if (a->cursor && t->meta) t->meta->cursor=*a->cursor;
    t->next=source->transactions; source->transactions=t;
    guard->leave(guard->ctx);
    struct fat_volume *v=&t->view;
    switch (a->op) {
    case FAT_TX_CREATE: e=fat_create_hint(v,a->directory,a->name,a->attr,a->alias_hint,&t->entry); break;
    case FAT_TX_LOOKUP: e=lookup_dependency(v,a); if (!e) e=fat_lookup(v,a->directory,a->name,&t->entry); break;
    case FAT_TX_NEXT: e=lookup_dependency(v,a); if (!e) e=fat_next(v,a->directory,a->directory_cursor,&t->entry); break;
    case FAT_TX_WRITE:
        e=fat_write_cursor(v,&t->entry,&t->meta->cursor,a->position,a->data,a->size,a->done); break;
    case FAT_TX_LOG_WRITE:
        e=fat_write_reserved_cursor(v,&t->entry,&t->meta->cursor,a->capacity,a->position,a->data,a->size,a->done); break;
    case FAT_TX_PUBLISH: e=fat_publish_reserved(v,&t->entry,a->flag); break;
    case FAT_TX_EXTEND: e=fat_extend(v,&t->entry,a->capacity); break;
    case FAT_TX_TRUNCATE: e=a->flag ? fat_recreate(v,&t->entry,a->attr) : fat_truncate(v,&t->entry,a->position); break;
    case FAT_TX_RESERVE: e=a->flag ? fat_reserve_accepted(v,&t->entry,a->capacity) : fat_reserve(v,&t->entry,a->capacity); break;
    case FAT_TX_REMOVE: e=fat_remove(v,&t->entry,a->flag); break;
    case FAT_TX_RENAME: e=fat_rename(v,&t->entry,a->directory,a->name); break;
    case FAT_TX_RENAME_REPLACE: e=fat_rename_replace(v,&t->entry,a->replacement ? &t->meta->replacement : 0,a->directory,a->name,a->flag); break;
    case FAT_TX_SET_METADATA: e=fat_set_metadata(v,&t->entry,a->attr,a->times); break;
    case FAT_TX_SET_LABEL: e=fat_set_label(v,a->name); break;
    case FAT_TX_COMMIT:
        e=cache_error(v->cache,v->dev);
        if (!e) e=v->readonly ? (v->writable_session ? -FS_EROFS : 0) :
            cache_barrier_record(v->cache,v->dev,&v->completion);
        if (e) e=barrier_result(v,e);
        break;
    default: e=-FS_EINVAL; break;
    }
    if (!e) e=transaction_publish(v,!v->write_behind && !t->buffered);
    if (!e && v->write_behind) {
        bool suspended=transaction_suspend(t);
        e=cache_ordered_tick(v->cache,v->dev);
        if (suspended) transaction_resume(t);
        if (!e) e=cache_completion(v->cache,v->dev,&v->completion);
    }
    /* Retirement cannot be cancelled: keep the list/node pins until a
     * namespace turn is available, but retain no cache pins while waiting. */
    phase=cost_switch(cost,COST_GUARD);
    guard->retire(guard->ctx);
    cost_switch(cost,phase);
    {
        /* Buffered growth already published its owning entry under the
         * guard. An unrelated legacy publisher may finish while the lazy
         * checkpoint waits. It cannot invalidate these accepted bytes.
         * Preserve any later same-slot rename/attribute update; a removed
         * or replaced target still fails the identity/chain comparison. */
        bool accepted_write=!e && (a->op==FAT_TX_WRITE || a->op==FAT_TX_EXTEND || (a->op==FAT_TX_RESERVE && a->flag)) &&
            t->target_initialized && t->target && !t->count &&
            t->target->parent==t->entry.parent && t->target->index==t->entry.index &&
            t->target->first==t->entry.first && t->target->size==t->entry.size &&
            t->target->chain_generation==t->entry.chain_generation;
        bool current=source->dev->media_generation==t->generation &&
            (source->mutation_sequence==t->sequence || accepted_write || data_only || (lookup && source->dev->media_generation==t->generation &&
             !source->dev->quarantined && source->mounted && reads_current(t)));
        if (!current && a->op!=FAT_TX_COMMIT && !(v->ro_reasons&FAT_RO_WRITE_ERROR)) e=-FS_EAGAIN;
        if (source->dev->media_generation!=t->generation) e=-FS_EIO;
        if (source->dev->media_generation==t->generation && t->durable_group>source->publication_durable)
            source->publication_durable=t->durable_group;
        if (!e) {
            if (accepted_write) t->entry=*t->target;
            if (a->entry && a->op!=FAT_TX_COMMIT && a->op!=FAT_TX_REMOVE) *a->entry=t->entry;
            if (a->replacement && t->meta) *a->replacement=t->meta->replacement;
            if (a->cursor && t->meta) *a->cursor=t->meta->cursor;
            if (a->op!=FAT_TX_LOOKUP) source->completion=v->completion;
            if (a->op==FAT_TX_SET_LABEL) memcpy(source->volume_label,v->volume_label,sizeof(source->volume_label));
        }
        if (v->defrag_redo && v->defrag_redo!=source->defrag_redo) {
            if (source->mounted && source->dev->media_generation==t->generation) {
                source->defrag_redo=v->defrag_redo; source->defrag_redo_more=v->defrag_redo_more;
                source->defrag_redo_count=v->defrag_redo_count; source->defrag_log_sector=v->defrag_log_sector;
                memcpy(source->defrag_redo_sector,v->defrag_redo_sector,sizeof(source->defrag_redo_sector));
                v->defrag_redo=v->defrag_redo_more=0; v->defrag_redo_count=0;
                if (source->prepare_cache) memset(source->prepare_cache->count,0,sizeof(source->prepare_cache->count));
                if (source->mutation_sequence!=UINT64_MAX) source->mutation_sequence++;
                transaction_visible(t);
            } else defrag_redo_forget(v);
        }
        if (v->readonly && !source->readonly && (current || (v->ro_reasons&FAT_RO_WRITE_ERROR)) && source->dev->media_generation==t->generation) {
            source->ro_reasons|=v->ro_reasons;
            fat_revoke_adopt(source,v);
        }
        struct fat_transaction **link=&source->transactions;
        while (*link && *link!=t) link=&(*link)->next;
        if (*link) *link=t->next;
        /* An interrupted plan returns unused journal promises to its owner.
         * Native speculative claims are simply released. Published clusters
         * already consumed their charge at the free-count exchange. */
        if (t->meta) {
            if (t->meta->capacity_claim) *t->meta->capacity_claim+=t->meta->claim_credit;
            source->capacity_reserved-=t->meta->claim_pending-t->meta->claim_credit;
        }
        guard->leave(guard->ctx);
    }
    transaction_free(t);
    return e;
}


#include "fat_startup.inc"

/* G29b: whole-file COW relocation, under the caller's exclusive volume
 * reservation. The old chain remains owned until update() is durable. */
static void defrag_mark(struct fat_volume *v, struct fat_defrag_info *info, uint32_t c, uint8_t bits)
{
    unsigned cell=(unsigned)(((uint64_t)(c-2)*FAT_DEFRAG_CELLS)/v->clusters);
    info->map[cell]|=bits;
}
static int defrag_chain(struct fat_volume *v, uint32_t first, uint32_t *count,
                        bool *fragmented, struct fat_defrag_info *info, uint8_t bits)
{
    *count=0; *fragmented=false;
    if (!first) return 0;
    for (uint32_t c=first;*count<v->clusters;) {
        if (!valid(v,c)) return -FS_EIO;
        if (!(*count&127)) fs_service();
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return e;
        (*count)++;
        if (info) defrag_mark(v,info,c,bits);
        if (eoc(v,n)) return 0;
        if (n!=c+1) *fragmented=true;
        c=n;
    }
    return -FS_EIO;
}
/* Ordinal traversal never accepts a directory slot or cluster from userspace.
 * Rewalking is deliberate: other callers cannot forge a target directory. */
static int defrag_walk(struct fat_volume *v, struct fat_defrag_info *info,
                        uint32_t ordinal, struct fat_entry *target,uint32_t *total)
{
    struct { uint32_t dir, cursor; } stack[SCAN_DEPTH];
    unsigned depth=1; uint32_t index=0;
    stack[0].dir=0; stack[0].cursor=0;
    while (depth) {
        fs_service();
        struct fat_entry file;
        int e=fat_next(v,stack[depth-1].dir,&stack[depth-1].cursor,&file);
        if (e==-FS_ENOENT) { depth--; continue; }
        if (e) return e;
        if (path_equal(file.alias,".") || path_equal(file.alias,"..")) continue;
        if (!(file.attr&FAT_ATTR_DIR)) {if(target && index==ordinal){*target=file;return 0;}index++;}
        if (info) {
            uint32_t count; bool fragmented;
            e=defrag_chain(v,file.first,&count,&fragmented,info,
                file.attr&FAT_ATTR_DIR ? FAT_MAP_DIRECTORY : FAT_MAP_USED);
            if (e) return e;
            if (!(file.attr&FAT_ATTR_DIR) && file.size) {
                info->files++;
                if (fragmented) {
                    info->fragmented++;
                    e=defrag_chain(v,file.first,&count,&fragmented,info,FAT_MAP_FRAGMENTED);
                    if (e) return e;
                }
            }
        }
        if (file.attr&FAT_ATTR_DIR) {
            if (depth==SCAN_DEPTH) return -FS_EIO;
            stack[depth].dir=file.first; stack[depth++].cursor=0;
        }
    }
    if(total)*total=index;
    return target ? 1 : 0;
}
int fat_defrag_analyze(struct fat_volume *v, struct fat_defrag_info *info)
{
    if (!v || !info || !v->mounted || !v->clusters) return -FS_EINVAL;
    memset(info,0,sizeof(*info)); info->clusters=v->clusters;
    for (uint32_t c=2;c<v->clusters+2;c++) {
        if (!(c&127)) fs_service();
        uint32_t n; int e=fat_get_cluster(v,c,&n); if (e) return e;
        if (!n) info->free_clusters++;
        defrag_mark(v,info,c,!n ? FAT_MAP_FREE : n==mask(v)-8 ? FAT_MAP_BAD : FAT_MAP_USED);
    }
    if (v->type==32) {
        uint32_t count; bool fragmented;
        int e=defrag_chain(v,v->root,&count,&fragmented,info,FAT_MAP_DIRECTORY); if (e) return e;
    }
    return defrag_walk(v,info,0,0,NULL);
}
#define DEFRAG_RUNS 64u
struct defrag_run { uint32_t first, count; };
static uint32_t defrag_cluster(const struct defrag_run *runs,unsigned count,uint32_t offset)
{
    for(unsigned i=0;i<count;i++) {
        if(offset<runs[i].count) return runs[i].first+offset;
        offset-=runs[i].count;
    }
    return 0;
}
/* Largest free runs first, without publishing any allocation until all
 * target bytes have been copied and flushed. The volume reservation pins
 * this plan throughout the ordinary COW publication. */
static int defrag_targets(struct fat_volume *v,uint32_t first,uint32_t count,
                           struct defrag_run runs[DEFRAG_RUNS],unsigned *used)
{
    unsigned old_runs=1;uint32_t c=first;
    for(uint32_t i=0;i<count;i++) {
        uint32_t next;int e=fat_get_cluster(v,c,&next);if(e)return e;
        if(i+1<count && next!=c+1)old_runs++;
        c=next;
    }
    unsigned n=0;uint32_t start=0,length=0;
    for(c=2;c<=v->clusters+2;c++) {
        uint32_t value=1;
        if(c<v->clusters+2) { int e=fat_get_cluster(v,c,&value);if(e)return e; }
        if(!(c&127))fs_service();
        if(!value) { if(!length)start=c;length++;continue; }
        if(!length)continue;
        unsigned at=0;while(at<n && (runs[at].count>length || (runs[at].count==length && runs[at].first<start)))at++;
        if(at<DEFRAG_RUNS) {
            if(n<DEFRAG_RUNS)n++;
            memmove(runs+at+1,runs+at,(n-at-1)*sizeof(*runs));runs[at]=(struct defrag_run){start,length};
        }
        length=0;
    }
    uint32_t remaining=count;
    *used=0;
    while(*used<n && remaining) {
        struct defrag_run *r=&runs[(*used)++];
        if(r->count>remaining)r->count=remaining;
        remaining-=r->count;
    }
    if(remaining || *used>=old_runs) *used=0;
    return 0;
}
static int defrag_move(struct fat_volume *v, uint32_t ordinal, uint64_t expected, bool *moved,
                       struct startup_record *profile, uint32_t *placement, struct fat_entry *selected)
{
    if (!v || !moved || !v->mounted || v->transaction || v->transactions) return -FS_EINVAL;
    *moved=false;
    if (expected!=v->mutation_sequence) return -FS_EAGAIN;
    int e=writable(v); if (e) return e;
    /* A cheap clean mount/removable insertion has not proved ownership.
     * Even with the optional early check off, reclaiming a source chain
     * requires that proof (a cross-link must never free another file). */
    if (v->scan_deferred || v->scan_fast || !v->scan_complete) {
        if ((e=fat_scan(v))) return e;
        if (v->ro_reasons&(FAT_RO_CORRUPT|FAT_RO_COPIES|FAT_RO_LOST)) return -FS_EROFS;
        fat_census_end(v); v->free_unknown=false;
    }
    struct fat_entry file;
    if (selected) file=*selected;
    else { e=defrag_walk(v,0,ordinal,&file,NULL); if (e) return e; }
    if (!file.size || !file.first) return 0;
    if (defrag_pinned_file(v,&file)) return 0;   /* fx-inuse round 3: a pending restart job binds it */
    uint32_t count; bool fragmented;
    if ((e=defrag_chain(v,file.first,&count,&fragmented,0,0))) return e;
    if (path_equal(file.alias,START_LOG) || path_equal(file.alias,DF_LOG)) return 0;
    uint32_t bytes=(uint32_t)v->spc*512;
    /* Preallocated/excess-tail files belong to the checker, not this tool. */
    if (count!=file.size/bytes+(file.size%bytes!=0)) return -FS_EIO;
    uint32_t run=0, first=0;
    for (uint32_t c=placement ? *placement : 2;c<v->clusters+2;c++) {
        if (!(c&127)) fs_service();
        uint32_t n; if ((e=fat_get_cluster(v,c,&n))) return e;
        run=n ? 0 : run+1;
        if (run==count) { first=c-count+1; break; }
    }
    struct defrag_run targets[DEFRAG_RUNS];unsigned target_count=0;
    if(first) { targets[0]=(struct defrag_run){first,count};target_count=1; }
    else if(fragmented && !profile) {
        if((e=defrag_targets(v,file.first,count,targets,&target_count)))return e;
    }
    if(!target_count || (!fragmented && !profile && targets[0].first>=file.first))
        return defrag_compact_file(v,&file,count,moved);
    uint8_t data[512]; uint32_t old=file.first;
    if ((e=publication_stage(v,FAT_P_DATA))) return e;
    for (uint32_t i=0,c=old;i<count;i++) {
        for (unsigned s=0;s<v->spc;s++) {
            if ((e=readsec(v,cluster_sector(v,c)+s,data)) ||
                (e=writesec(v,cluster_sector(v,defrag_cluster(targets,target_count,startup_offset(profile,i)))+s,data))) return e;
        }
        uint32_t n; if ((e=fat_get_cluster(v,c,&n))) return e; c=n;
    }
    if ((e=barrier(v)) || (e=publication_stage(v,FAT_P_CHAIN))) return e;
    for (uint32_t i=0;i<count;i++)
        if ((e=set_cluster(v,defrag_cluster(targets,target_count,startup_offset(profile,i)),i+1==count ? mask(v) : defrag_cluster(targets,target_count,startup_offset(profile,i+1))))) return e;
    if ((e=barrier(v))) return e;
    v->free_clusters-=count;
    file.first=defrag_cluster(targets,target_count,startup_offset(profile,0));
    if ((e=update(v,&file))) return e;
    /* Directory publication has completed. Reclaim cannot damage its data. */
    if ((e=release_chain(v,old)) || (e=hints(v))) return e;
    if (placement) *placement=first+count;
    if (profile) profile->first=file.first;
    *moved=true;
    return 0;
}
#include "fat_defrag_dirs.inc"
int fat_defrag_step(struct fat_volume *v,uint32_t ordinal,uint64_t expected,bool *moved)
{
    int e=defrag_move(v,ordinal,expected,moved,0,0,0);
    if(e!=1)return e;
    uint32_t files=0;e=defrag_walk(v,NULL,0,NULL,&files);if(e)return e;
    return defrag_directory_step(v,ordinal-files,expected,moved);
}

/* fx-fatrace: the entry whose short entry is slot index, a recorded
 * position (startup_record), under its 8.3 alias, as fat_next from that slot
 * returned it before next_entry began skipping an entry whose long-name
 * slots lie before the cursor (a listing cursor never stops there). */
static int startup_entry_at(struct fat_volume *v, uint32_t dir, uint32_t index, struct fat_entry *e) {
    /* A stale index past the walk limit is no entry (fat_next), not damage. */
    if (!fixed_root(v,dir) && index/(16u*v->spc)>=v->clusters) return -FS_ENOENT;
    uint8_t b[32]; int r=dir_read(v,dir,index,b); if (r) return r;
    if (!owner_slot(b)) return -FS_ENOENT;
    memset(e,0,sizeof(*e)); e->parent=dir; e->index=index; e->lfn_index=index;
    if (alias_decode(b,e->alias)) return corrupt(v,"directory_alias",dir);
    memcpy(e->name,e->alias,strlen(e->alias)+1); decode_entry(v,b,e); return 0;
}
int fat_defrag_startup_step(struct fat_volume *v,uint32_t ordinal,uint64_t expected,uint32_t *placement,bool *moved)
{
    if (!v || !v->mounted || v->transaction || v->transactions || !placement ||
        *placement<2 || *placement>v->clusters+2 || !moved) return -FS_EINVAL;
    *moved=false;
    if (expected!=v->mutation_sequence) return -FS_EAGAIN;
    struct startup_log *log=fs_page_alloc(); if (!log) return -FS_ENOMEM;
    struct fat_entry saved={0}, target; int e=startup_load(v,log,&saved);
    unsigned valid=0; uint8_t sorted[START_FILES];
    for (unsigned i=0;!e && i<START_FILES;i++) {
        struct startup_record *r=&log->files[i];
        if (!r->uses) continue;
        int found=startup_entry_at(v,r->parent,r->index,&target);
        if (found || !startup_match(v,r,&target) || (target.attr&FAT_ATTR_DIR)) { r->uses=0; continue; }
        unsigned j=valid++;
        while (j && (log->files[sorted[j-1]].uses<r->uses ||
            (log->files[sorted[j-1]].uses==r->uses && log->files[sorted[j-1]].recent<r->recent))) {
            sorted[j]=sorted[j-1]; j--;
        }
        sorted[j]=(uint8_t)i;
    }
    struct startup_record *profile=0;
    if (!e && ordinal<valid) {
        profile=&log->files[sorted[ordinal]];
        e=startup_entry_at(v,profile->parent,profile->index,&target);
    } else if (!e) {
        uint32_t rest=ordinal-valid;
        for (uint32_t i=0;;i++) {
            e=defrag_walk(v,0,i,&target,NULL); if (e) break;
            bool recorded=false;
            for (unsigned j=0;j<valid;j++) if (startup_match(v,&log->files[sorted[j]],&target)) recorded=true;
            if (!recorded && !rest--) break;
        }
    }
    if (!e) e=defrag_move(v,0,expected,moved,profile,profile ? placement : 0,&target);
    if (!e && *moved && profile) e=startup_save(v,log,&saved);
    fs_page_free(log);
    if(e==1) {
        uint32_t files=0;e=defrag_walk(v,NULL,0,NULL,&files);
        if(!e)e=defrag_directory_step(v,ordinal-files,expected,moved);
    }
    return e;
}

#include "fat_convert.inc"
#include "native_layout_fat.inc"
