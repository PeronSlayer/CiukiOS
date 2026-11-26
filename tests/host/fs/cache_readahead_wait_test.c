/* fx-dosdisk: read-ahead a sequential stream queued is the storage writer's
 * work until it is issued. Production cache.c, synthetic clock and transport.
 *
 * Replay of a DOS VM loading a file in 4 KiB reads (dos_unified_ifs.c
 * rw_transfer): the second adjacent read opens the 16 KiB window (C4) and
 * queues it; the kick wakes the P_DEVICE writer at the reader's next blocking
 * point, which is the device wait of the same stream's next demand read, so
 * that writer pass finds a demand read in flight and issues nothing. The
 * writer's next wait must then be the read-ahead retry, not the idle
 * housekeeping wait: since fx-idle43 that wait is 250 ms (it was a fixed
 * 10 ms poll before), and the queued window was left for a quarter of a
 * second while every further 4 KiB became the reader's own device command.
 * Fails on the code before fx-dosdisk: cache_writer_wait_ms answers 250 with
 * a window queued.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "cache.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned checks, commands, sectors, writes;
static uint32_t now_ms = 5000;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"readahead wait line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
#define IDLE_MS 250u /* mount.c storage_writer_wait_ms: idle housekeeping */
/* Negative control: -DDOSDISK_BEFORE compiles this replay against the cache
 * sources before fx-dosdisk (no owed flag, no retry bound); it then fails at
 * the wait after the deferred pass in step 3. */
#ifdef DOSDISK_BEFORE
#define CACHE_PREFETCH_RETRY_MS 10u
#define OWED(c) false
#define OWED_KNOWN false
#else
#define OWED(c) ((c)->prefetch_owed)
#define OWED_KNOWN true
#endif
uint32_t fs_host_clock_ms(void) { return now_ms; }
static uint8_t pattern(uint64_t lba) { return (uint8_t)(lba*7u+3u); }
static int read_blocks(struct blkdev *d,uint64_t lba,uint32_t count,void *buffer) {
    (void)d; commands++; sectors+=count;
    for (uint32_t i=0;i<count;i++) memset((uint8_t *)buffer+i*512u,pattern(lba+i),512);
    return 0;
}
static int write_blocks(struct blkdev *d,uint64_t lba,uint32_t count,const void *buffer) {
    (void)d; (void)lba; (void)count; (void)buffer; writes++; return 0;
}
static int flush_blocks(struct blkdev *d) { (void)d; return 0; }
/* One demand read of a stream, split where the writer can run: begin and
 * transfer, then end and queue (fat.c fat_read_stream). */
static void demand_begin(struct block_cache *c,struct blkdev *d,struct cache_stream *s,uint64_t offset,unsigned bytes) {
    uint8_t buffer[4096]; CHECK(bytes<=sizeof(buffer));
    cache_stream_begin(c,s,d,offset);
    CHECK(!cache_read_run(c,d,offset/512,bytes/512,buffer));
    for (unsigned i=0;i<bytes;i+=512) CHECK(buffer[i]==pattern(offset/512+i/512));
}
static void demand_end(struct cache_stream *s,uint64_t offset,unsigned bytes) {
    uint32_t window=cache_stream_end(s,offset,bytes,true);
    if (window) cache_stream_queue(s,(offset+bytes)/512,window/512);
}
static void demand(struct block_cache *c,struct blkdev *d,struct cache_stream *s,uint64_t offset,unsigned bytes) {
    demand_begin(c,d,s,offset,bytes); demand_end(s,offset,bytes);
}

int main(void)
{
    struct block_cache cache;
    struct blkdev dev={.read=read_blocks,.write=write_blocks,.flush=flush_blocks,.capacity=1u<<20,
        .sector_size=512,.media_generation=1,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,4u*1024u*1024u));
    struct cache_stream file={0};

    /* 1. An idle cache keeps the housekeeping wait (fx-idle43). */
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS && !OWED(&cache));
    CHECK(!cache_prefetch_tick(&cache));
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS);

    /* 2. Two adjacent 4 KiB reads open the window and queue 16 KiB. */
    demand(&cache,&dev,&file,0,4096);
    CHECK(!file.pending && cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS); /* one read is not a stream */
    demand(&cache,&dev,&file,4096,4096);
    CHECK(file.window_bytes==CACHE_PREFETCH_MIN && file.pending==CACHE_PREFETCH_MIN/512 && file.lba==16);
    CHECK(commands==2 && sectors==16);

    /* 3. The writer runs while the stream's next demand read is in flight:
     * it issues nothing, and the window stays queued. */
    uint64_t offset=8192;
    demand_begin(&cache,&dev,&file,offset,4096);
    CHECK(cache.demand_active==1);
    unsigned before=commands;
    CHECK(!cache_prefetch_tick(&cache) && commands==before && file.pending);
    /* The defect: the writer's wait after that pass. */
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==CACHE_PREFETCH_RETRY_MS);
    /* A shorter bound of the caller (census, quick removal) still wins. */
    CHECK(cache_writer_wait_ms(&cache,now_ms,3)==3);
    demand_end(&file,offset,4096); offset+=4096;
    CHECK(!cache.demand_active && file.pending); /* queued once, not requeued while pending */

    /* 4. The retry finds no demand read and issues the rest of the window
     * as one speculative command; the reader's next reads are cache hits. */
    now_ms+=CACHE_PREFETCH_RETRY_MS;
    before=commands; unsigned read_before=sectors;
    CHECK(cache_prefetch_tick(&cache));
    CHECK(commands==before+1 && sectors-read_before==CACHE_PREFETCH_MIN/512-8 && !file.pending && !file.outstanding);
    CHECK(cache.prefetch_commands==1 && !OWED(&cache));
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS); /* nothing owed: housekeeping again */
    before=commands;
    demand(&cache,&dev,&file,offset,4096); offset+=4096;
    demand(&cache,&dev,&file,offset,4096); offset+=4096;
    CHECK(commands==before && file.useful>=8192); /* served by the read-ahead */

    /* 5. A seek cancels a queued window (C4: cancel on seek). The flag may
     * lag by one bounded writer pass; that pass clears it. */
    demand(&cache,&dev,&file,offset,4096); offset+=4096;
    CHECK(file.pending && OWED(&cache)==OWED_KNOWN);
    cache_stream_cancel(&file);
    CHECK(!file.pending);
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)<=CACHE_PREFETCH_RETRY_MS);
    before=commands;
    CHECK(!cache_prefetch_tick(&cache) && commands==before && !OWED(&cache));
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS);

    /* 6. Two streams: the second window is still owed after the first was
     * issued, and an explicit request or due dirty data stays sooner. */
    struct cache_stream other={0};
    demand(&cache,&dev,&file,400000*512ull,4096); demand(&cache,&dev,&file,400000*512ull+4096,4096);
    CHECK(file.pending);
    demand(&cache,&dev,&other,800000*512ull,4096);
    CHECK(!file.pending); /* the other stream's demand decays it (C4: competing demand) */
    demand(&cache,&dev,&other,800000*512ull+4096,4096);
    CHECK(other.pending && OWED(&cache)==OWED_KNOWN);
    cache_writer_kick(&cache);
    CHECK(!cache_writer_wait_ms(&cache,now_ms,IDLE_MS)); /* explicit request: due now */
    cache_writer_wait(&cache,IDLE_MS);                    /* returns at once and consumes it */
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==CACHE_PREFETCH_RETRY_MS);
    CHECK(cache_prefetch_tick(&cache) && !other.pending);
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS);

    /* 7. Closing a stream with a queued window leaves nothing owed after
     * the next pass. */
    struct cache_stream third={0};
    demand(&cache,&dev,&third,600000*512ull,4096);
    demand(&cache,&dev,&third,600000*512ull+4096,4096);
    CHECK(third.pending);
    cache_stream_close(&third);
    CHECK(!cache_prefetch_tick(&cache) && !OWED(&cache));
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS);

    /* 8. Dirty debt over the budget defers read-ahead to the write-back
     * the writer's own deadline schedules: no retry meanwhile, and the pass
     * after the write-back issues the window. */
    struct cache_stream fourth={0};
    demand(&cache,&dev,&fourth,700000*512ull,4096);
    demand(&cache,&dev,&fourth,700000*512ull+4096,4096);
    CHECK(fourth.pending && OWED(&cache)==OWED_KNOWN);
    uint8_t bytes[512];
    for (unsigned i=0;cache.dirty_bytes<=cache.dirty_budget;i++) { memset(bytes,(int)i,sizeof(bytes)); CHECK(!cache_write(&cache,&dev,900000+i,bytes)); }
    CHECK(!cache_prefetch_tick(&cache) && fourth.pending && !OWED(&cache));
    for (unsigned pass=0;pass<64 && cache.dirty_bytes;pass++) { now_ms+=1000; (void)cache_writeback_tick(&cache,now_ms); }
    CHECK(!cache.dirty_bytes && writes);
    CHECK(cache_prefetch_tick(&cache) && !fourth.pending && !OWED(&cache));
    CHECK(cache_writer_wait_ms(&cache,now_ms,IDLE_MS)==IDLE_MS);

    cache_stream_close(&fourth);
    cache_stream_close(&other);
    cache_stream_close(&file);
    cache_destroy(&cache);
    printf("PASS fx-dosdisk read-ahead wait: queued window bounds the writer wait to %u ms (idle %u ms), issued as one command after a deferred pass, cancelled/closed windows end the retry (%u checks)\n",
           CACHE_PREFETCH_RETRY_MS,IDLE_MS,checks);
    return 0;
}
