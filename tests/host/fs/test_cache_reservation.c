/* Reserved cache publication: actual cache/barrier concurrency, no timing
 * threshold substitutions. SPDX-License-Identifier: GPL-2.0-only */
#include "cache.h"
#include <ciuki/blkpart.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sched.h>
static struct block_cache cache;
static uint8_t disk[64][512];
static atomic_bool stalled, entered, resume_io;
static unsigned commands;
static int read_disk(struct blkdev *d,uint64_t lba,uint32_t n,void *out) {
    assert(!blkdev_range(d,lba,n)); commands++; memcpy(out,disk[lba],n*512); return 0;
}
static int write_disk(struct blkdev *d,uint64_t lba,uint32_t n,const void *in) {
    assert(!blkdev_range(d,lba,n)); commands++;
    if (atomic_load(&stalled)) {
        atomic_store(&entered,true);
        while (!atomic_load(&resume_io)) sched_yield();
    }
    memcpy(disk[lba],in,n*512); return 0;
}
static int flush_disk(struct blkdev *d) { (void)d; commands++; return 0; }
static struct blkdev dev={.read=read_disk,.write=write_disk,.flush=flush_disk,
    .capacity=64,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
static void *barrier_thread(void *arg) { (void)arg; assert(!cache_barrier(&cache,&dev)); return 0; }
struct publication_call { struct cache_reservation *reservation; const struct cache_image *images;
    unsigned count; int result; atomic_bool started,done; };
static void *publication_thread(void *arg) {
    struct publication_call *call=arg;
    atomic_store(&call->started,true);
    call->result=cache_publish(call->reservation,call->images,call->count,0);
    atomic_store(&call->done,true); return 0;
}
static unsigned refreshes;
static void refresh_parent(void *ctx,struct blkdev *d) {
    struct blkpart *part=ctx;
    assert(d==&part->block); refreshes++; (void)blkpart_device(part);
}
static void stale_hot_parent(void) {
    struct blkpart part;
    struct partition extent={.start=0,.count=64};
    assert(!blkpart_init(&part,&dev,&extent));
    cache.refresh=refresh_parent; cache.refresh_ctx=&part;
    uint8_t data[512],snapshot[512],unchanged[512];
    memset(data,0x37,sizeof(data)); memset(unchanged,0xab,sizeof(unchanged));
    struct cache_reserve_sector set[]={{7,snapshot,0}};
    struct cache_image image={0,data};
    struct cache_reservation r;
    for (unsigned fault=0;fault<2;fault++) {
        assert(!cache_write(&cache,&part.block,7,data));
        unsigned old_refreshes=refreshes;
        unsigned old=commands; uint32_t dirty=cache.dirty_bytes;
        memcpy(snapshot,unchanged,sizeof(snapshot));
        /* Preparation saw a healthy view; its parent changes before the
         * entirely resident dirty set is admitted. No transport is needed
         * to observe either failure. */
        uint32_t prepared_generation=part.block.media_generation;
        if (fault) dev.media_generation++; else dev.quarantined=true;
        assert(!part.block.quarantined && part.block.media_generation==prepared_generation);
        assert(cache_reserve(&cache,&part.block,set,1,&r)==-FS_EIO);
        assert(refreshes==old_refreshes+1 && !r.cache);
        assert(cache_publish(&r,&image,1,0)==-FS_EINVAL);
        assert(commands==old && cache.dirty_bytes==dirty && !cache.reserved_bytes);
        assert(!memcmp(snapshot,unchanged,sizeof(snapshot)));
        for (unsigned i=0;i<CACHE_PAGE_SLOTS;i++) assert(!cache.inline_page.b[i].pins);
        for (struct cache_meta *m=cache.meta;m;m=m->next)
            for (unsigned i=0;i<m->count;i++)
                for (unsigned j=0;j<CACHE_PAGE_SLOTS;j++) assert(!m->pages[i].b[j].pins);
        cache_invalidate(&cache,&part.block,true);
        dev.quarantined=false; (void)blkpart_device(&part);
    }
    uint64_t accepted; uint32_t epoch;
    /* Unknown refresh callbacks cannot be called by hint validation. */
    unsigned old_refreshes=refreshes;
    assert(!cache_lookup_version(&cache,&part.block,&accepted,&epoch));
    assert(refreshes==old_refreshes);
    cache.refresh=0; cache.refresh_ctx=0;
    puts("PASS IS5 resident-dirty admission: stale parent quarantine/generation rejected, no pins/credits/snapshot/publication/transport");
}
int main(void) {
    assert(!cache_init(&cache,8192));
    uint8_t before[512],first[512],second[512],readback[512];
    memset(first,0x89,512); memset(second,0x98,512);
    struct cache_reserve_sector set[]={{3,before,0},{5,0,0}};
    struct cache_reservation r;
    assert(!cache_reserve(&cache,&dev,set,2,&r));
    assert(cache.reserved_bytes==1024 && !cache.dirty_bytes);
    assert(!memcmp(before,disk[3],512));
    /* Pinned descriptors survive an eviction walk and stay readable. */
    for (unsigned i=10;i<64;i++) assert(!cache_read(&cache,&dev,i,readback));
    assert(r.blocks[0]->lba==3 && r.blocks[1]->lba==5);
    struct cache_image images[]={{0,first},{1,second}};
    unsigned old=commands;
    /* Publication queues for another task's metadata mutex. Recursive
     * cache acquisition is invalid; it is not a publication retry reason. */
    fs_lock_take(&cache.lock);
    struct publication_call publication={.reservation=&r,.images=images,.count=2}; pthread_t publisher;
    assert(!pthread_create(&publisher,0,publication_thread,&publication));
    while (!atomic_load(&publication.started)) sched_yield();
    assert(!atomic_load(&publication.done));
    assert(commands==old && !cache.dirty_bytes && !memcmp(r.blocks[0]->data,before,512));
    fs_lock_drop(&cache.lock); assert(!pthread_join(publisher,0));
    assert(!publication.result && atomic_load(&publication.done) && commands==old);
    assert(cache.dirty_bytes==1024 && !cache.reserved_bytes);
    assert(r.blocks[0]->order==r.group && r.blocks[1]->order==r.group);
    uint64_t detached=r.published;
    /* A repeated FAT-sector version cannot erase its undurable predecessor. */
    images[0].data=second;
    assert(cache_publish(&r,images,1,detached)==-FS_EAGAIN);
    assert(!memcmp(r.blocks[0]->data,first,512));
    atomic_store(&stalled,true); pthread_t worker;
    assert(!pthread_create(&worker,0,barrier_thread,0));
    while (!atomic_load(&entered)) sched_yield();
    assert(cache_publish(&r,images,1,detached)==-FS_EAGAIN);
    atomic_store(&resume_io,true); assert(!pthread_join(worker,0));
    assert(!memcmp(disk[3],first,512));
    assert(cache.reserved_bytes==1024 && !cache.dirty_bytes);
    old=commands;
    assert(!cache_publish(&r,images,1,detached) && commands==old);
    assert(r.dependency==detached && r.published>detached);
    assert(!cache_barrier(&cache,&dev) && !memcmp(disk[3],second,512));
    cache_release(&r); cache_release(&r);
    assert(!cache.reserved_bytes && !cache.dirty_bytes);
    /* Invalid image sets are atomic failures. Unpublished reservations never
     * write media; invalidation/remount fences both bytes and credit epochs. */
    assert(!cache_reserve(&cache,&dev,set,2,&r));
    struct cache_image duplicate[]={{0,first},{0,second}};
    assert(cache_publish(&r,duplicate,2,0)==-FS_EINVAL);
    old=commands; cache_invalidate(&cache,&dev,true);
    assert(cache_publish(&r,images,1,0)==-FS_EIO);
    cache_release(&r); assert(!cache.reserved_bytes && commands==old);
    assert(!cache_reserve(&cache,&dev,set,2,&r));
    assert(!cache_publish(&r,images,1,0));
    cache_release(&r); /* published debt outlives the pin */
    assert(!cache.reserved_bytes && cache.dirty_bytes==512);
    assert(!cache_barrier(&cache,&dev));
    struct cache_reserve_sector duplicate_set[]={{3,0,0},{3,0,0}};
    assert(cache_reserve(&cache,&dev,duplicate_set,2,&r)==-FS_EINVAL);
    /* f1-89 Amendment 1 item 1: a cold sector reserved with a fill image is
     * never read; unpublished, it does not survive as a cached copy. */
    uint8_t fill_image[512]; memset(fill_image,0x5f,512); memset(disk[40],0x11,512);
    struct cache_reserve_sector fill_set[]={{40,0,fill_image},{41,0,fill_image}};
    cache_invalidate(&cache,&dev,false); old=commands;
    assert(!cache_reserve(&cache,&dev,fill_set,2,&r) && commands==old);
    cache_release(&r);
    assert(!cache_read(&cache,&dev,40,readback) && !memcmp(readback,disk[40],512) && commands==old+1);
    /* Published chunks of one C2 group share the device's latest group;
     * once another publication advanced the frontier, a new group follows. */
    assert(!cache_reserve(&cache,&dev,fill_set,2,&r));
    struct cache_image chunk[]={{0,fill_image}};
    assert(!cache_publish(&r,chunk,1,0)); uint64_t group=r.group; cache_release(&r);
    assert(!cache_reserve(&cache,&dev,fill_set,2,&r)); r.group_hint=group;
    struct cache_image chunk2[]={{1,fill_image}};
    assert(!cache_publish(&r,chunk2,1,0) && r.group==group); cache_release(&r);
    struct cache_reserve_sector other_set[]={{42,0,fill_image}};
    assert(!cache_reserve(&cache,&dev,other_set,1,&r) && !cache_publish(&r,chunk,1,0) && r.group>group); cache_release(&r);
    assert(!cache_reserve(&cache,&dev,fill_set,2,&r)); r.group_hint=group;
    assert(!cache_publish(&r,chunk2,1,0) && r.group>group); cache_release(&r);
    assert(!cache_barrier(&cache,&dev) && !memcmp(disk[41],fill_image,512) && !memcmp(disk[40],fill_image,512));
    /* fx-is5hl: resident dirty versions need zero additional credits even
     * exactly at H. Previously this reservation drained unrelated blocks
     * before returning; with ordered metadata that can wait for its age. */
    for (unsigned i=0;i<4;i++) assert(!cache_write(&cache,&dev,50+i,first));
    assert(cache.dirty_bytes==2*cache.dirty_budget);
    struct cache_reserve_sector hot[]={{50,before,0},{51,0,0}};
    old=commands;
    assert(!cache_reserve(&cache,&dev,hot,2,&r));
    assert(commands==old && !cache.reserved_bytes && cache.dirty_bytes==2048);
    assert(!memcmp(before,first,512));
    assert(!cache_publish(&r,images,2,0)); cache_release(&r);
    assert(commands==old && !cache.reserved_bytes && cache.dirty_bytes==2048);
    assert(!cache_barrier(&cache,&dev));
    assert(!memcmp(disk[50],second,512) && !memcmp(disk[51],second,512));
    puts("PASS IS5 hot metadata reservation at H: zero new credits, zero transport/flush, exact snapshot and publication");
    stale_hot_parent();
    cache_destroy(&cache); assert(!blk_request_pool_host_cleanup());
    puts("PASS reserved cache: cold pins, eviction, atomic failure, FIFO metadata admission, active barrier, repeated-sector dependency, credits, abort and generation fencing, fill without read, shared group only while latest");
    return 0;
}
