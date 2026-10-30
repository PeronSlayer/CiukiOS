/* H57: real FreeDOS-fork calls plus production write-behind scheduling.
 * Only BIOS, physical transport, clock and supervisor dispatch are modeled.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vm/dos_save_store.h"
#include <ciuki/blkpart.h>
#include <assert.h>
extern volatile uint64_t g_ticks;
struct blkdev *durability_provider_open(struct vfs *,const struct dos_save_identity *);
struct dos_save *durability_provider_save(void);
void durability_provider_bind(struct dos_file_volume *);
void durability_provider_buffer(void);
void durability_provider_close(void);
void durability_provider_tick(unsigned);
void durability_provider_poll(void);
void durability_provider_due(void);
unsigned durability_provider_notifications(void);
void durability_provider_supervisor_start(void);
void durability_provider_supervisor_stop(void);
void durability_provider_pause(void);
unsigned durability_provider_runs(void);
unsigned durability_provider_pauses(void);
unsigned durability_provider_ticks(void);
int durability_provider_ready(void *);
static bool perf_enabled,perf_cut,perf_counting;
static bool perf_threaded,perf_no_kick;
static unsigned perf_suppressed;
void __real_proc_notify(void);
void __wrap_proc_notify(void) {
    if (perf_no_kick) { perf_suppressed++; return; }
    __real_proc_notify();
}
static uint8_t *perf_disk;
static struct blkdev perf_device;
static struct fat_volume perf_fat;
static struct vfs perf_space;
static struct vfs_table perf_table;
static struct blkpart perf_part;
static struct dos_save_identity perf_id={.kernel=2};
static uint64_t perf_commands,perf_bytes,perf_flushes,perf_ata_us;
static unsigned perf_max_pending,perf_committed_size,perf_live_size;
static uint64_t perf_gate_io,perf_gate_tick,perf_longest;
void klog(const char *fmt,...) {
    if (!perf_enabled) return;
    va_list args; va_start(args,fmt); vprintf(fmt,args); va_end(args); putchar('\n');
}
uint32_t fs_host_clock_ms(void) { return (uint32_t)g_ticks; }
static int perf_read(struct blkdev *d,uint64_t lba,uint32_t n,void *out) {
    int e=blkdev_range(d,lba,n); if (e) return e;
    memcpy(out,perf_disk+lba*512u,(size_t)n*512);
    if (perf_counting) { perf_commands++; perf_ata_us+=100+(uint64_t)n*512*1000000/33000000; }
    return 0;
}
static int perf_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *in) {
    int e=blkdev_range(d,lba,n); if (e) return e;
    memcpy(perf_disk+lba*512u,in,(size_t)n*512);
    if (perf_counting) { perf_commands++; perf_bytes+=(uint64_t)n*512; perf_ata_us+=100+(uint64_t)n*512*1000000/33000000; }
    return 0;
}
static int perf_flush(struct blkdev *d) {
    (void)d;
    if (perf_counting) { perf_commands++; perf_flushes++; perf_ata_us+=8000; }
    return 0;
}
#define PERF_OK(expr) do { int result_=(expr); if (result_) { fprintf(stderr,"H57 DOSPERF %s = %d\n",#expr,result_); abort(); } } while (0)
static struct blkdev *perf_source(void) {
    struct blkdev *p=durability_provider_open(&perf_space,&perf_id);
    durability_provider_buffer();
    struct partition part={.start=63,.count=262144u-63u};
    PERF_OK(blkpart_init(&perf_part,p,&part));
    struct blkdev *view=blkpart_device(&perf_part); view->logical=true; return view;
}
static struct blkdev *perf_open(void) {
    /* 64 MiB outer FAT16; the trimmed boot fixture is the immutable base.
     * Overlay boot-time BIOS writes before mounting exactly as the VM does. */
    perf_disk=calloc(131072,512); assert(perf_disk);
    uint8_t *b=perf_disk; b[0]=0xeb; b[1]=0x3c; b[2]=0x90;
    memcpy(b+3,"CIUPERF ",8); fs_wr16(b+11,512); b[13]=8; fs_wr16(b+14,1); b[16]=2;
    fs_wr16(b+17,512); fs_wr32(b+32,131072); b[21]=0xf8; fs_wr16(b+22,65);
    b[38]=0x29; fs_wr32(b+39,0x640065); memcpy(b+43,"DOSPERF    ",11);
    memcpy(b+54,"FAT16   ",8); b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(b+(1+i*65)*512,0xfff8); fs_wr16(b+(1+i*65)*512+2,0xffff); }
    perf_device=(struct blkdev){.read=perf_read,.write=perf_write,.flush=perf_flush,
        .capacity=131072,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    PERF_OK(fat_mount(&perf_fat,&CACHE,&perf_device,0,131072,true));
    vfs_init(&perf_space); PERF_OK(vfs_attach(&perf_space,2,&perf_fat));
    PERF_OK(vfs_table_init(&perf_space,&perf_table,2));
    PERF_OK(vfs_mkdir(&perf_table,"C:\\SYSTEM",0)); PERF_OK(vfs_mkdir(&perf_table,"C:\\SYSTEM\\DOS",0));
    size_t base_bytes=image_bytes;
    for (unsigned i=0;i<TOTAL_SECTORS;i++) if (overlay[i] && base_bytes<(size_t)(i+1)*512) base_bytes=(size_t)(i+1)*512;
    assert(base_bytes<=64u*1024*1024);
    uint8_t *base=calloc(1,base_bytes); assert(base); memcpy(base,image,image_bytes);
    for (unsigned i=0;i<TOTAL_SECTORS && (size_t)i*512<base_bytes;i++) if (overlay[i]) memcpy(base+(size_t)i*512,overlay[i],512);
    int h=vfs_open(&perf_table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    size_t done=0; PERF_OK(vfs_write(&perf_table,h,base,base_bytes,&done)); assert(done==base_bytes); free(base);
    PERF_OK(vfs_commit(&perf_table,h)); PERF_OK(vfs_close(&perf_table,h));
    memset(perf_id.base,'a',64); perf_id.base[64]=0;
    struct blkdev *source=perf_source();
    if (perf_threaded) durability_provider_supervisor_start();
    return source;
}
static void perf_schedule(unsigned ms) {
    /* A runnable supervisor consumes a notification once, even when the
     * guest has postponed the idle deadline between PIT and dispatch. */
    durability_provider_tick(ms); durability_provider_poll();
}
static void perf_before_gate(void) { perf_gate_io=perf_ata_us; perf_gate_tick=g_ticks; }
static void perf_after_gate(void) {
    uint64_t elapsed=(g_ticks-perf_gate_tick)*1000u+perf_ata_us-perf_gate_io;
    if (elapsed>perf_longest) perf_longest=elapsed;
    struct dos_save *s=durability_provider_save();
    if (s->pending>perf_max_pending) perf_max_pending=s->pending;
    perf_counting=true;
    if (perf_threaded) g_ticks+=35; /* no PIT and no supervisor dispatch */
    else perf_schedule(35); /* observed reflected-interrupt spacing, not ATA time */
    if (perf_cut && IFS.stats.written_bytes>=6u*1024*1024 && s->pending) { stopped=0; x86emu_stop(E); }
}
static void perf_finish(void) {
    if (perf_threaded) durability_provider_supervisor_stop();
    struct fat_entry entry; CVOL.table.request=0;
    PERF_OK(vfs_stat(&CVOL.table,"C:\\GROW.DAT",&entry)); perf_live_size=entry.size;
    printf("H57 DOSPERF live_size=%u pending=%u max_pending=%u notifications=%u committed_bytes=%u cache_bytes=%u ATA_commands=%llu physical_bytes=%llu barriers=%llu ATA_model_us=%llu longest_request_us=%llu\n",
        perf_live_size,durability_provider_save()->pending,perf_max_pending,durability_provider_notifications(),
        durability_provider_save()->committed,8u*1024*1024,(unsigned long long)perf_commands,
        (unsigned long long)perf_bytes,(unsigned long long)perf_flushes,(unsigned long long)perf_ata_us,(unsigned long long)perf_longest);
    if (perf_threaded) {
        printf("H57 NOTIFY kick=%u pauses=%u supervisor_runs=%u suppressed=%u PIT_ticks=%u\n",
            !perf_no_kick,durability_provider_pauses(),durability_provider_runs(),perf_suppressed,
            durability_provider_ticks());
        assert(!durability_provider_ticks());
        assert(durability_provider_pauses());
        if (perf_no_kick) {
            /* Same request sequence, with only the capacity proc_notify
             * removed: no supervisor service, then a watermark timeout. */
            assert(stopped==1 && IFS.stats.failed==1 && IFS.stats.critical==1);
            assert(perf_live_size>=1500000 && perf_live_size<2u*1024*1024);
            assert(dos_save_buffer_pressure(durability_provider_save()));
            assert(!durability_provider_notifications() && !durability_provider_runs());
            assert(perf_suppressed==1 && !perf_flushes && !perf_commands);
            assert(perf_longest>=DOS_FILE_WRITE_BUDGET_US);
            puts("H57 NOTIFY negative=watermark-timeout assertions=complete");
            return;
        }
        assert(durability_provider_runs() && durability_provider_notifications());
        assert(!perf_suppressed);
    }
    assert(perf_longest<=2000000);
    assert(perf_max_pending<=3584 && !durability_provider_save()->failed);
    if (stopped==0 && !perf_cut) {
        assert(perf_live_size==IFS.stats.written_bytes && !IFS.stats.critical);
        assert(perf_bytes<=(uint64_t)perf_live_size*202/100 && perf_flushes<=54);
        assert(perf_ata_us<=12000000);
    }
}
static unsigned perf_walk(struct fat_volume *v,uint32_t c,uint8_t *seen) {
    unsigned count=0;
    while (c>=2 && c<0xfff8) {
        assert(c<v->clusters+2 && !seen[c]); seen[c]=1; count++;
        PERF_OK(fat_get_cluster(v,c,&c));
    }
    assert(c>=0xfff8 || !count); return count;
}
static void perf_audit_dir(struct fat_volume *v,uint32_t dir,uint8_t *seen,unsigned depth) {
    assert(depth<16);
    if (dir) (void)perf_walk(v,dir,seen);
    uint32_t cursor=0; struct fat_entry entry; int e;
    while (!(e=fat_next(v,dir,&cursor,&entry))) {
        if (!strcmp(entry.name,".") || !strcmp(entry.name,"..") || (entry.attr&FAT_ATTR_VOLUME)) continue;
        if (entry.attr&FAT_ATTR_DIR) perf_audit_dir(v,entry.first,seen,depth+1);
        else assert(perf_walk(v,entry.first,seen)==(entry.size+(unsigned)v->spc*512-1)/((unsigned)v->spc*512));
    }
    assert(e==-FS_ENOENT);
}
static void perf_cleanup(void) {
    /* No final journal commit on the cut: abandon the logical mount and
     * discard the outer cache, then replay the actually written prefix. */
    perf_counting=false; durability_provider_close();
    vfs_table_destroy(&perf_table); vfs_destroy(&perf_space); cache_destroy(&CACHE);
    if (stopped!=0) { free(perf_disk); return; }
    unsigned pages=512u*1024*1024/4096;
    PERF_OK(cache_init(&CACHE,cache_initial_bytes(pages,pages-4096,4096)));
    PERF_OK(fat_mount(&perf_fat,&CACHE,&perf_device,0,131072,true));
    vfs_init(&perf_space); PERF_OK(vfs_attach(&perf_space,2,&perf_fat)); PERF_OK(vfs_table_init(&perf_space,&perf_table,2));
    struct blkdev *view=perf_source();
    PERF_OK(dos_file_volume_open(&CVOL,&CACHE,view,true)); durability_provider_bind(&CVOL);
    struct fat_entry entry; PERF_OK(vfs_stat(&CVOL.table,"C:\\GROW.DAT",&entry)); perf_committed_size=entry.size;
    assert(entry.size && entry.size<=perf_live_size);
    if (perf_cut) assert(entry.size<perf_live_size); else assert(entry.size==perf_live_size);
    int h=vfs_open(&CVOL.table,"C:\\GROW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(h>=0);
    uint8_t data[4096]; size_t done; unsigned at=0;
    while (at<entry.size) {
        PERF_OK(vfs_read(&CVOL.table,h,data,sizeof(data),&done)); assert(done);
        for (unsigned i=0;i<done;i++) assert(data[i]==0x5a);
        at+=(unsigned)done;
    }
    assert(at==entry.size); PERF_OK(vfs_close(&CVOL.table,h));
    uint8_t *seen=calloc(CVOL.fat.clusters+2,1); assert(seen);
    perf_audit_dir(&CVOL.fat,0,seen,0);
    for (unsigned c=2;c<CVOL.fat.clusters+2;c++) {
        uint32_t value; PERF_OK(fat_get_cluster(&CVOL.fat,c,&value));
        assert((value!=0)==(seen[c]!=0));
    }
    free(seen);
    assert(!CVOL.fat.readonly && !(CVOL.fat.ro_reasons&FAT_RO_COPIES));
    printf("H57 DOSPERF replay_size=%u live_size=%u cut=%u FAT=consistent crosslinks=0 lost_clusters=0 data=verified\n",perf_committed_size,perf_live_size,perf_cut);
    PERF_OK(dos_file_volume_abandon(&CVOL)); durability_provider_close();
    vfs_table_destroy(&perf_table); vfs_destroy(&perf_space); free(perf_disk);
}
