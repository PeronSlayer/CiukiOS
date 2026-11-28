/* Batched C2: public VFS and direct FAT writes, time/byte boundaries,
 * device-cache persistence subsets and every physical cut point.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main previous_fs_main
#include "test_fs.c"
#undef main
static uint32_t clock_ms=100;
uint32_t fs_host_clock_ms(void) { return clock_ms; }

/* Stop the caller after DATA admission, before FAT/directory publication.
 * Pressure can empty the dirty list without making the device cache durable. */
static void pressure_debt(struct fake *f, bool fail)
{
    OK(cache_init(&cache,256*1024));
    f->reorder=true;
    unsigned count=cache.dirty_budget/512;
    uint64_t first=f->dev.capacity-count;
    for (unsigned i=0;i<count;i++) OK(cache_write_ordered(&cache,&f->dev,first+i,big+i*512,CACHE_DATA));
    CHECK(cache_writeback_due(&cache,clock_ms));
    f->fail_flush=fail;
    int e=cache_writeback_tick(&cache,clock_ms);
    struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state));
    if (fail) {
        CHECK(e==-FS_EIO && f->flush_calls==1 && state.incomplete && state.error==-FS_EIO);
        CHECK(cache_barrier(&cache,&f->dev)==-FS_EIO);
    } else {
        CHECK(!e && f->flush_calls==1 && !f->pending_count && !cache.dirty_bytes);
        CHECK(!state.incomplete && state.accepted==state.durable);
        for (unsigned i=0;i<count;i++) {
            OK(fake_raw_read(f,first+i,readback)); CHECK(!memcmp(readback,big+i*512,512));
        }
        CHECK(!cache.writeback_pending);
        clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==1);
    }
    cache_destroy(&cache); fake_power_loss(f); fake_reset(f); f->reorder=false;
    puts(fail ? "PASS interrupted pressure batch: flush failure remains sticky" :
        "PASS interrupted pressure batch: pressure completes the captured DATA and final flush in one drain");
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

static void timer_boundary(struct fake *f, bool online)
{
    mounted(f,true); int a=create("C:/FIRST.BIN"),b=create("C:/SECOND.BIN");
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
    /* DATA, detached allocation, LFNs, and owning directory/final hints. */
    OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==before+4);
    struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete);
    clock_ms+=1000; OK(cache_writeback_tick(&cache,clock_ms)); CHECK(f->flush_calls==before+4);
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
        if (!strcmp(argv[1],"--pressure-debt")) { pressure_debt(&f,false); pressure_debt(&f,true); }
        else { CHECK(!strcmp(argv[1],"--lazy-cuts")); cuts(&f,true); }
        fake_close(&f); CHECK(!fs_host_contig_live); return 0;
    }
    CHECK(argc==4);
    for (unsigned i=1;i<4;i++) {
        struct fake f; OK(fake_open(&f,argv[i])); f.undo_enabled=true;
        pressure_debt(&f,false); pressure_debt(&f,true);
        byte_boundary(&f,false,false); byte_boundary(&f,true,false);
        byte_boundary(&f,false,true); byte_boundary(&f,true,true);
        timer_boundary(&f,false); timer_boundary(&f,true); cuts(&f,false);
        fake_close(&f);
    }
    CHECK(!fs_host_contig_live);
    puts("PASS C2 all FAT types: VFS/direct writer byte bounds, shared-file timer, idle durability and power cuts");
    return 0;
}
