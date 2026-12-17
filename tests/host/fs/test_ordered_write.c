/* Batched C2: public VFS and direct FAT writes, time/byte boundaries,
 * device-cache persistence subsets and every physical cut point.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main previous_fs_main
#include "test_fs.c"
#undef main
#include <pthread.h>
#include <stdatomic.h>
static uint32_t clock_ms=100;
uint32_t fs_host_clock_ms(void) { return clock_ms; }

/* Stop the caller after DATA admission, before FAT/directory publication.
 * fx-integfix11 round 2 (lead decision D1, option B; Windows 98 VCACHE lazy
 * writer, fat-metadata-write-behind.md "Lazy writer scheduling and
 * pressure"): crossing the dirty budget is a writer wakeup, not pressure.
 * The writer writes the eligible DATA and empties the dirty list, but the
 * open ordered batch keeps its device-cache flush debt until its age, 1 MiB,
 * explicit or 2x-budget pressure checkpoint (pressure_boundary below). */
static void pressure_debt(struct fake *f, bool fail)
{
    OK(cache_init(&cache,256*1024));
    f->reorder=true;
    unsigned count=cache.dirty_budget/512;
    uint64_t first=f->dev.capacity-count;
    for (unsigned i=0;i<count;i++) OK(cache_write_ordered(&cache,&f->dev,first+i,big+i*512,CACHE_DATA));
    CHECK(cache_writeback_due(&cache,clock_ms));
    OK(cache_writeback_tick(&cache,clock_ms));
    CHECK(f->writes==count && !f->flush_calls && !cache_dirty_bytes(&cache,&f->dev));
    CHECK(f->pending_count==count);
    struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state));
    CHECK(state.incomplete && state.accepted>state.durable);
    CHECK(cache.writeback_pending && !cache_writeback_due(&cache,clock_ms));
    clock_ms+=999;
    CHECK(!cache_writeback_due(&cache,clock_ms));
    OK(cache_writeback_tick(&cache,clock_ms)); CHECK(!f->flush_calls && f->pending_count==count);
    clock_ms++;
    CHECK(cache_writeback_due(&cache,clock_ms));
    f->fail_flush=fail;
    int e=cache_writeback_tick(&cache,clock_ms);
    OK(cache_completion(&cache,&f->dev,&state));
    if (fail) {
        CHECK(e==-FS_EIO && f->flush_calls==1 && state.incomplete && state.error==-FS_EIO);
        CHECK(cache_barrier(&cache,&f->dev)==-FS_EIO);
    } else {
        /* The batch used only the DATA phase: one device flush ("Empty
         * phases issue no flush", fat-metadata-write-behind.md Round 2). */
        CHECK(!e && f->flush_calls==1 && !f->pending_count && !cache.dirty_bytes);
        CHECK(!state.incomplete && state.accepted==state.durable);
        for (unsigned i=0;i<count;i++) {
            OK(fake_raw_read(f,first+i,readback)); CHECK(!memcmp(readback,big+i*512,512));
        }
        CHECK(!cache.writeback_pending);
        clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==1);
    }
    cache_destroy(&cache); fake_power_loss(f); fake_reset(f); f->reorder=false;
    puts(fail ? "PASS interrupted budget wakeup: flush failure remains sticky" :
        "PASS interrupted budget wakeup: DATA written without a checkpoint, flush debt retained until the age checkpoint");
}

/* The 2x-budget boundary is pressure: a producer past it waits for the live
 * writer, which takes the early checkpoint at once (no age deadline passes:
 * the clock does not move), and the producer then finishes its write. */
struct pressure_producer { struct fake *f; uint64_t first; unsigned count; _Atomic int result; _Atomic bool done; };
static void *pressure_producer(void *arg)
{
    struct pressure_producer *p=arg; int e=0;
    for (unsigned i=0;i<p->count && !e;i++)
        e=cache_write_ordered(&cache,&p->f->dev,p->first+i,big+i*512,CACHE_DATA);
    atomic_store(&p->result,e); atomic_store(&p->done,true); return 0;
}
static void pressure_boundary(struct fake *f, bool fail)
{
    OK(cache_init(&cache,256*1024));
    f->reorder=true; cache.writer_online=true;
    /* Three budgets: past the 2x boundary, then a sub-budget tail. */
    unsigned count=3*cache.dirty_budget/512;
    struct pressure_producer p={.f=f,.first=f->dev.capacity-count,.count=count};
    struct cache_stats st; struct timespec nap={0,1000000};
    pthread_t thread; CHECK(!pthread_create(&thread,0,pressure_producer,&p));
    unsigned spins=0;
    do { cache_stats(&cache,&st); CHECK(++spins<20000); if (!st.writer_waits) nanosleep(&nap,0); }
    while (!st.writer_waits && !atomic_load(&p.done));
    /* No writer ran: the producer stopped at the boundary, nothing issued. */
    CHECK(!atomic_load(&p.done) && !f->writes && !f->flush_calls);
    CHECK(cache_dirty_bytes(&cache,&f->dev)>2*cache.dirty_budget-512);
    f->fail_flush=fail;
    int first_error=0;
    while (!atomic_load(&p.done)) {
        int e=cache_writeback_tick(&cache,clock_ms); if (e && !first_error) first_error=e;
        CHECK(++spins<40000); nanosleep(&nap,0);
    }
    CHECK(!pthread_join(thread,0));
    struct cache_completion state;
    if (fail) {
        CHECK(first_error==-FS_EIO && f->flush_calls==1 && atomic_load(&p.result)==-FS_EIO);
        OK(cache_completion(&cache,&f->dev,&state)); CHECK(state.incomplete && state.error==-FS_EIO);
        CHECK(cache_barrier(&cache,&f->dev)==-FS_EIO);
    } else {
        /* The pressure checkpoint ran before any age deadline: the captured
         * DATA is durable with one flush (only the DATA phase is used). */
        CHECK(!first_error && !atomic_load(&p.result) && f->flush_calls==1);
        unsigned tail=f->pending_count;
        CHECK(cache_dirty_bytes(&cache,&f->dev)+tail*512<cache.dirty_budget);
        clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms));
        CHECK(f->flush_calls==2 && !f->pending_count && !cache.dirty_bytes);
        OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete && state.accepted==state.durable);
        for (unsigned i=0;i<count;i++) {
            OK(fake_raw_read(f,p.first+i,readback)); CHECK(!memcmp(readback,big+i*512,512));
        }
        clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==2);
    }
    cache.writer_online=false;
    cache_destroy(&cache); fake_power_loss(f); fake_reset(f); f->reorder=false;
    puts(fail ? "PASS 2x-budget pressure checkpoint: flush failure remains sticky and fails the waiting producer" :
        "PASS 2x-budget pressure checkpoint: the waiting producer's captured DATA and flush complete before the age deadline");
}

static void byte_boundary(struct fake *f, bool direct, bool online)
{
    mounted(f,true);
    int h=create("C:/BATCH.BIN");
    struct fat_entry file; OK(vfs_stat(&table,"C:/BATCH.BIN",&file));
    unsigned before=f->flush_calls;
    cache.writer_online=online;
    for (unsigned at=0;at<1024*1024;at+=65536) {
        size_t done=0;
        if (direct) OK(fat_write(&vol,&file,at,big+at,65536,&done));
        else OK(vfs_write(&table,h,big+at,65536,&done));
        CHECK(done==65536);
        if (online) CHECK(f->flush_calls==before);
        else if (f->flush_calls>before) CHECK(at+65536>=768*1024); /* data plus charged phase images */
    }
    if (online) {
        CHECK(cache_writeback_due(&cache,clock_ms));
        OK(cache_writeback_tick(&cache,clock_ms));
        /* Initialization/allocation/link, then LFNs before owning entries;
         * hints can share the final directory flush. */
        CHECK(f->flush_calls-before>=3 && f->flush_calls-before<=5);
    }
    struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state));
    if (online) CHECK(!state.incomplete && state.accepted==state.durable);
    if (direct) OK(fat_commit(&vol)); else OK(vfs_commit(&table,h));
    if (f->flush_calls-before<3 || f->flush_calls-before>12)
        fprintf(stderr,"ordered bytes FAT%u direct=%u online=%u flushes=%u\n",vol.type,direct,online,f->flush_calls-before);
    CHECK(f->flush_calls-before>=3 && f->flush_calls-before<=12);
    OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete);
    if (!direct) OK(vfs_stat(&table,"C:/BATCH.BIN",&file));
    size_t done; OK(fat_read(&vol,&file,0,readback,1024*1024,&done));
    CHECK(done==1024*1024 && !memcmp(big,readback,done));
    cache.writer_online=false;
    OK(vfs_close(&table,h)); unmounted(); fake_reset(f);
    if (online) puts("PASS IS5 online checkpoint: 1 MiB accepted with zero caller flushes; worker allocation/link checkpoints and explicit completion preserve exact bytes");
}

static void timer_boundary(struct fake *f, bool online, bool long_names)
{
    mounted(f,true);
    int a=create(long_names ? "C:/First.bin" : "C:/FIRST.BIN");
    int b=create(long_names ? "C:/Second.bin" : "C:/SECOND.BIN");
    cache.writer_online=online;
    unsigned before=f->flush_calls; size_t done;
    OK(vfs_write(&table,a,"first",5,&done)); OK(vfs_write(&table,b,"second",6,&done));
    CHECK(f->flush_calls==before);
    clock_ms+=999; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==before);
    clock_ms++;
    if (online) {
        OK(vfs_write(&table,a,"third",5,&done));
        CHECK(done==5 && f->flush_calls==before && cache_writeback_due(&cache,clock_ms));
    }
    /* DATA -> detached allocation -> owning directory/final hints. Only
     * mixed-case names add an intervening NAMES phase; empty phases never
     * flush. Neither fresh empty file has a live tail to link. */
    unsigned checkpoints=long_names ? 4u : 3u;
    OK(cache_writeback_tick(&cache,clock_ms));
    CHECK(f->flush_calls==before+checkpoints);
    struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete);
    clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==before+checkpoints);
    OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete);
    cache.writer_online=false;
    OK(vfs_close(&table,a)); OK(vfs_close(&table,b)); unmounted(); fake_reset(f);
    if (online) puts("PASS IS5 online age boundary: next small write wakes worker without transport; ordered phases and final flush finish in one drain");
}

static int cut_work(struct fake *f)
{
    unsigned cut=f->cut_at; f->cut_at=0;
    mounted(f,true); f->events=0; f->cut_at=cut;
    /* Keep the old EOF and the new links in different FAT sectors. A cut
     * can persist the live link before the new tail's sector/mirror. */
    vol.next_free=vol.clusters/2;
    int h=vfs_open(&table,"C:/TAIL.BIN",VFS_READ|VFS_WRITE,0,0);
    if (h<0) { abandon(); return h; }
    size_t done; uint64_t at;
    int e=vfs_seek(&table,h,512,VFS_SEEK_SET,&at);
    for (unsigned i=0;!e && i<5;i++) e=vfs_write(&table,h,big+512+i*517,517,&done);
    /* Seek gap crosses several clusters; every gap byte must be initialized. */
    if (!e) e=vfs_seek(&table,h,10001,VFS_SEEK_SET,&at);
    if (!e) e=vfs_write(&table,h,"tail",4,&done);
    if (!e) { clock_ms+=1000; e=cache_writeback_tick(&cache,clock_ms); }
    if (!e) e=vfs_commit(&table,h);
    abandon(); return e;
}
static void cuts(struct fake *f, bool lazy)
{
    /* Durable seed, independent of the interrupted batch's undo set. */
    f->undo_enabled=false; mounted(f,true); int h=create("C:/TAIL.BIN"); size_t done;
    OK(vfs_write(&table,h,big,512,&done)); OK(vfs_commit(&table,h)); OK(vfs_close(&table,h)); unmounted();
    f->undo_enabled=true; unsigned trials=0;
    for (unsigned mode=0;mode<4;mode++) {
        fake_reset(f); f->reorder=mode!=0; f->cut_mode=mode-1;
        OK(cut_work(f)); unsigned events=f->events; fake_reset(f);
        for (unsigned cut=1;cut<=events;cut++) {
            f->cut_at=cut; CHECK(cut_work(f)<0 && f->cut); fake_power_loss(f);
            if (lazy) {
                OK(cache_init(&cache,0)); OK(fat_mount_lazy(&vol,&cache,&f->dev,0,f->dev.capacity));
                CHECK(vol.mount_pending && vol.readonly);
                vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
            } else mounted(f,false);
            struct fat_entry file; OK(fat_lookup(&vol,vol.root,"TAIL.BIN",&file));
            CHECK(file.size==512 || file.size==10005);
            OK(fat_read(&vol,&file,0,readback,file.size,&done)); CHECK(done==file.size);
            for (unsigned at=0;at<done;at++) {
                uint8_t expected=at<512+5*517 ? seed(at) : at<10001 ? 0 : (uint8_t)"tail"[at-10001];
                CHECK(readback[at]==expected);
            }
            CHECK(!(vol.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT)));
            if (lazy) {
                unsigned turns=0;
                while (vol.census) {
                    CHECK(++turns<100000);
                    int step=fat_census_step(&vol,1);
                    if (step<0) fprintf(stderr,"lazy recovery mode=%u cut=%u step=%d reasons=%u\n",mode,cut,step,vol.ro_reasons);
                    CHECK(step>=0);
                }
                CHECK(!vol.mount_pending && vol.scan_complete);
                CHECK(!(vol.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT)));
            }
            OK(fat_enable_write(&vol)); unmounted();
            for (unsigned copy=0;copy<2;copy++) {
                struct scan_result scan=independent_scan(f->fd,copy);
                CHECK(!scan.crosslinks && !scan.corrupt && !scan.lost && !scan.divergent);
            }
            fake_reset(f); trials++;
        }
    }
    f->reorder=false;
    printf("PASS FAT%u %s C2 power cuts=%u four persistence modes: old/new length, exact data/zero gap, no crosslinks/corrupt owners\n",vol.type,lazy ? "lazy" : "synchronous",trials);
}
int main(int argc,char **argv)
{
    for (unsigned i=0;i<sizeof(big);i++) big[i]=seed(i);
    if (argc==3) {
        struct fake f; OK(fake_open(&f,argv[2])); f.undo_enabled=true;
        if (!strcmp(argv[1],"--pressure-debt")) {
            pressure_debt(&f,false); pressure_debt(&f,true);
            pressure_boundary(&f,false); pressure_boundary(&f,true);
        }
        else { CHECK(!strcmp(argv[1],"--lazy-cuts")); cuts(&f,true); }
        fake_close(&f); CHECK(!fs_host_contig_live); return 0;
    }
    CHECK(argc==4);
    for (unsigned i=1;i<4;i++) {
        struct fake f; OK(fake_open(&f,argv[i])); f.undo_enabled=true;
        pressure_debt(&f,false); pressure_debt(&f,true);
        pressure_boundary(&f,false); pressure_boundary(&f,true);
        byte_boundary(&f,false,false); byte_boundary(&f,true,false);
        byte_boundary(&f,false,true); byte_boundary(&f,true,true);
        timer_boundary(&f,false,false); timer_boundary(&f,true,false);
        timer_boundary(&f,false,true); timer_boundary(&f,true,true); cuts(&f,false);
        fake_close(&f);
    }
    CHECK(!fs_host_contig_live);
    puts("PASS C2 all FAT types: VFS/direct writer byte bounds, shared-file timer, idle durability and power cuts");
    return 0;
}
