/* fx-t31-ui: the storage writer is woken once per wait, not once per kick.
 * T23 img31c (3ad8ec67): `[storage] writer_busy passes=852 kicks=1558309
 * window_ms=2000` while the Quake III Demo setup copied its files, and
 * `stretch_max_ms=1788 task=storage-writer` with the stretch EIP in
 * wait_wake: every dirty block of the write-back scan rescheduled (and woke)
 * the writer, each wake walking the wait queue with interrupts off.
 * Production cache code, synthetic clock and transport. Fails on the code
 * before fx-t31-ui: the event sequence advanced once per kick.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "cache.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned checks, writes;
static uint32_t now_ms = 1000;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"writer kick line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
uint32_t fs_host_clock_ms(void) { return now_ms; }
static int read_blocks(struct blkdev *d,uint64_t lba,uint32_t count,void *buffer) {
    (void)d; (void)lba; memset(buffer,0,count*512u); return 0;
}
static int write_blocks(struct blkdev *d,uint64_t lba,uint32_t count,const void *buffer) {
    (void)d; (void)lba; (void)count; (void)buffer; writes++; return 0;
}
static int flush_blocks(struct blkdev *d) { (void)d; return 0; }
static uint32_t wakes(struct block_cache *c) { return __atomic_load_n(&c->writer_kick.sequence,__ATOMIC_ACQUIRE); }

int main(void)
{
    struct block_cache cache;
    struct blkdev dev={.read=read_blocks,.write=write_blocks,.flush=flush_blocks,
        .capacity=65536,.sector_size=512,.media_generation=3,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,1024u*1024u));
    const unsigned budget_blocks=cache.dirty_budget/512u, total=budget_blocks*3;
    uint8_t bytes[512];
    /* 1. Writes over the dirty budget request write-back on every block; no
     * writer waits meanwhile, so at most one wake is owed. */
    uint32_t kicks0=cache.writer_kicks, wake0=wakes(&cache);
    for (unsigned i=0;i<total;i++) { memset(bytes,(int)i,sizeof(bytes)); CHECK(!cache_write(&cache,&dev,1000+i,bytes)); }
    CHECK(cache.writer_kicks-kicks0>=total-budget_blocks);
    CHECK(wakes(&cache)-wake0<=1);
    /* 2. The writer's next wait re-arms exactly one wake. Write-back is due,
     * so the wait returns at once without sleeping. */
    cache_writer_wait(&cache,10);
    uint32_t wake1=wakes(&cache);
    memset(bytes,0x5a,sizeof(bytes)); CHECK(!cache_write(&cache,&dev,1000+total,bytes));
    memset(bytes,0xa5,sizeof(bytes)); CHECK(!cache_write(&cache,&dev,1000+total+1,bytes));
    CHECK(wakes(&cache)==wake1+1);
    /* 3. The img31c instance: a write-back pass whose device cannot take the
     * batch now (barrier active) rescans every dirty block. Its schedule is
     * published once; a kick while nobody waits costs no wake. */
    cache_writer_wait(&cache,10);
    struct cache_device *state=&cache.devices[0];
    state->barrier_active=true;
    uint32_t wake2=wakes(&cache), kicks2=cache.writer_kicks, visits=(uint32_t)cache.writeback_visits;
    now_ms+=10;
    CHECK(cache_writeback_due(&cache,now_ms));
    CHECK(!cache_writeback_tick(&cache,now_ms));
    CHECK((uint32_t)cache.writeback_visits-visits>=total);
    CHECK(cache.writer_kicks-kicks2<=1);
    CHECK(wakes(&cache)-wake2<=1);
    CHECK(cache_writer_wait_ms(&cache,now_ms,250)==250);
    state->barrier_active=false;
    /* The real barrier owner drains the finite batch before releasing it. */
    CHECK(!cache_barrier(&cache,&dev) && !cache.dirty_bytes);
    /* 4. Newly dirtied work still schedules and empties the cache. */
    memset(bytes,0x51,sizeof(bytes)); CHECK(!cache_write(&cache,&dev,50000,bytes));
    for (unsigned pass=0;pass<64 && cache.dirty_bytes;pass++) { now_ms+=1000; (void)cache_writeback_tick(&cache,now_ms); }
    CHECK(!cache.dirty_bytes && writes);
    cache_destroy(&cache);
    printf("PASS fx-t31-ui cache writer kicks: %u writes over budget cost <=1 wake, one wake per wait, scan of %u dirty blocks <=1 kick (%u checks)\n",
           total,total,checks);
    return 0;
}
