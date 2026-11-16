/* H57: real FreeDOS-fork calls plus production write-behind scheduling.
 * Only BIOS, physical transport, clock and supervisor dispatch are modeled.
 * SPDX-License-Identifier: GPL-2.0-only */
/* fs_port.h already included the host libc clock. The freestanding ABI's
 * clock constant must not redefine it in this combined host harness. */
#pragma push_macro("CLOCKS_PER_SEC")
#undef CLOCKS_PER_SEC
#include "vm/dos_save_store.h"
#pragma pop_macro("CLOCKS_PER_SEC")
#include <ciuki/blkpart.h>
#include <assert.h>
extern volatile uint64_t g_ticks;
struct blkdev *durability_provider_open(struct vfs *,const struct dos_save_identity *);
struct dos_save *durability_provider_save(void);
void durability_provider_bind(struct dos_file_volume *);
void durability_provider_buffer(void);
void durability_provider_read_cache(void);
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
bool durability_provider_gate_busy(void);
int durability_provider_ready(void *);
uint32_t durability_provider_progress(void *,uint64_t *);
void durability_provider_clock(uint64_t (*)(void *));
static bool perf_enabled,perf_cut,perf_counting;
static bool perf_pakread;
static unsigned perf_pakread_late,perf_pakread_expired;
static uint64_t pakread_chain_before,pakread_fat_before;
static uint64_t pakread_chain_max,pakread_fat_max;
static unsigned pakread_blocks;
static uint64_t pakread_requests,pakread_steps,pakread_steps_max;
static bool pakread_hot,pakread_exact,pakread_measure;
static uint64_t pakread_hot_requests,pakread_hot_steps,pakread_hot_max;
static unsigned pakread_hot_windows;
/* Count the actual fork's IFS requests, including nested physical BASE.IMG
 * reads. Inner VFS evidence is returned to its enclosing read once. */
void fs_read_observer(const struct fs_read_evidence *e) {
    const struct vfs_request *r=fs_request_current();
    if (!perf_pakread || !IFS.active || (r && r->read_evidence)) return;
    pakread_requests++; pakread_steps+=e->chain_steps;
    if (e->chain_steps>pakread_steps_max) pakread_steps_max=e->chain_steps;
    if (pakread_hot) {
        pakread_hot_requests++; pakread_hot_steps+=e->chain_steps;
        if (e->chain_steps>pakread_hot_max) pakread_hot_max=e->chain_steps;
        if (pakread_exact && !pakread_measure) assert(e->chain_steps<=64);
    }
}
static bool perf_threaded,perf_no_kick;
static bool perf_hard_cap,perf_cap_wait;
static bool perf_slow,perf_stall,perf_stalled;
static bool perf_real_space,perf_exhaust;
static unsigned perf_initial_free;
static unsigned perf_slow_commits,perf_late_resumes;
static unsigned perf_cap_hits,perf_cap_drains,perf_cap_pending,perf_commits;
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
static uint64_t perf_gate_io,perf_gate_tick,perf_longest,perf_wall_longest;
static uint64_t perf_work[2][FS_WORK_COUNT],perf_gate_work[2][FS_WORK_COUNT];
static uint64_t perf_gate_written,perf_low_cost,perf_high_cost,perf_work_longest;
static struct timespec perf_cpu_start;
static uint64_t perf_commit_work,perf_commit_io,perf_commit_max;
static uint64_t perf_headers,perf_hash_bytes,perf_commit_headers,perf_commit_hash;
static uint64_t perf_commit_flushes,perf_commit_commands,perf_commit_tick;
static uint64_t perf_commit_fat,perf_commit_dir,perf_commit_links;
static struct timespec perf_commit_cpu;
/* Optional repeatable host scheduling pressure; never changes the guest's
 * clock, data, admission result or journal protocol. */
static uint32_t perf_delay_seed;
static void perf_delay(void) {
    if (!perf_delay_seed) return;
    uint32_t x=perf_delay_seed;
    x^=x<<13; x^=x>>17; x^=x<<5; perf_delay_seed=x;
    if (!(x&15u)) { struct timespec delay={0,(long)(x%200u+1u)*1000}; nanosleep(&delay,0); }
}
static uint64_t perf_total_work(void) {
    uint64_t n=0;
    for (unsigned l=0;l<2;l++) for (unsigned k=0;k<FS_WORK_COUNT;k++) n+=perf_work[l][k];
    return n;
}
static void pakread_completed(struct vfs_table *t,size_t done) {
    if (t==&CVOL.table && done==(perf_pakread_late==1 ? 12u : 1216u)) {
        /* Stall only after a real native file chunk has reached the IFS.
         * No byte/count/error is replaced by this clock-only seam.
         * fx-dosvm-beta1: 3 s, past the old 2 s query budget; a read has
         * no wall-clock budget, so nothing may expire or shorten. */
        assert(t->request && t->request->deadline==UINT64_MAX);
        g_ticks+=3000;
        perf_pakread_expired++;
    }
}
static void pakread_observe(struct vfs_table *t,size_t n,bool complete) {
    if (t==&CVOL.table || n!=65536) return;
    if (!complete) {
        pakread_chain_before=perf_work[0][FS_WORK_CHAIN];
        pakread_fat_before=perf_work[0][FS_WORK_FAT_ENTRY];
    } else {
        uint64_t links=perf_work[0][FS_WORK_CHAIN]-pakread_chain_before;
        uint64_t entries=perf_work[0][FS_WORK_FAT_ENTRY]-pakread_fat_before;
        if (links>pakread_chain_max) pakread_chain_max=links;
        if (entries>pakread_fat_max) pakread_fat_max=entries;
        pakread_blocks++;
        /* The 64 MiB maximum fixture, fragmented into 4 KiB clusters,
         * needs at most 16384 positioning links plus 32 run decodes.
         * Cost is in the chain length, never in the 256 VM cache slots. */
        assert(links<=16384 && entries<=16416);
    }
}
void fs_host_work(enum fs_work_kind kind,bool logical,unsigned units) {
    if (!perf_counting) return;
    if (kind==FS_WORK_SAVE_HEADER) { perf_headers+=units; return; }
    if (kind==FS_WORK_SAVE_HASH) { perf_hash_bytes+=units; return; }
    if (kind<FS_WORK_COUNT) { perf_work[logical][kind]+=units; return; }
    if (kind==FS_WORK_CAPACITY) {
        perf_delay();
        perf_cap_hits++; perf_cap_wait=true;
        unsigned pending=durability_provider_save()->pending;
        if (pending>perf_cap_pending) perf_cap_pending=pending;
        /* The rejected provider sector is still inside the FAT operation. */
        assert(CVOL.space.turn_owner[2] && durability_provider_gate_busy());
    } else if (kind==FS_WORK_COMMIT_BEGIN) {
        perf_delay();
        perf_commits++; perf_commit_work=perf_total_work(); perf_commit_io=perf_ata_us;
        perf_commit_headers=perf_headers; perf_commit_hash=perf_hash_bytes;
        perf_commit_flushes=perf_flushes; perf_commit_commands=perf_commands; perf_commit_tick=g_ticks;
        perf_commit_fat=perf_work[0][FS_WORK_FAT_READ]; perf_commit_dir=perf_work[0][FS_WORK_DIR_READ];
        perf_commit_links=perf_work[0][FS_WORK_CHAIN];
        clock_gettime(CLOCK_THREAD_CPUTIME_ID,&perf_commit_cpu);
    } else if (kind==FS_WORK_COMMIT_END) {
        perf_delay();
        struct timespec end; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&end);
        uint64_t cpu=(uint64_t)((int64_t)(end.tv_sec-perf_commit_cpu.tv_sec)*1000000000+
            end.tv_nsec-perf_commit_cpu.tv_nsec)/1000;
        uint64_t work=perf_total_work()-perf_commit_work,io=perf_ata_us-perf_commit_io;
        /* A completed nonempty batch takes six seconds on the slow disk.
         * This advances the same request wall clock used by production. */
        if (perf_slow && units && !perf_stalled) { g_ticks=perf_commit_tick+6000; perf_slow_commits++; }
        if (work+io>perf_commit_max) perf_commit_max=work+io;
        printf("H57 COMMIT sectors=%u work_us=%llu ATA_us=%llu model_us=%llu cpu_us=%llu barriers=%llu commands=%llu headers=%llu hash_bytes=%llu outer_fat_reads=%llu outer_dir_reads=%llu outer_links=%llu device_ms=%llu\n",
            units,(unsigned long long)work,(unsigned long long)io,(unsigned long long)(work+io),(unsigned long long)cpu,
            (unsigned long long)(perf_flushes-perf_commit_flushes),(unsigned long long)(perf_commands-perf_commit_commands),
            (unsigned long long)(perf_headers-perf_commit_headers),(unsigned long long)(perf_hash_bytes-perf_commit_hash),
            (unsigned long long)(perf_work[0][FS_WORK_FAT_READ]-perf_commit_fat),
            (unsigned long long)(perf_work[0][FS_WORK_DIR_READ]-perf_commit_dir),
            (unsigned long long)(perf_work[0][FS_WORK_CHAIN]-perf_commit_links),(unsigned long long)(g_ticks-perf_commit_tick));
        if (!perf_stalled && !perf_exhaust) {
            assert(perf_headers-perf_commit_headers==units);
            assert(perf_hash_bytes-perf_commit_hash==(uint64_t)units*2016);
        }
    }
}
static int perf_ready(void *arg) {
    /* Deliberately bypass watermark admission until the production provider
     * rejects a sector at its real hard cap, inside a FAT transaction. */
    if (perf_hard_cap && !perf_cap_wait) return 0;
    assert(!CVOL.space.turn_owner[2] && !CVOL.space.reserved && !CVOL.space.mutating);
    assert(!durability_provider_gate_busy());
    unsigned committed=durability_provider_save()->committed;
    int e=durability_provider_ready(arg);
    if (perf_slow && !perf_stall && !e && durability_provider_save()->committed>committed) {
        /* A runnable VM resumes late after the successful six-second
         * drain: 31 s in one call, but only 25 s without progress. */
        g_ticks+=25000; perf_late_resumes++;
    }
    if (perf_cap_wait && !e) {
        assert(durability_provider_save()->committed>committed);
        perf_cap_drains++; perf_cap_wait=false;
    }
    return e;
}
static uint64_t perf_work_units(void) {
    uint64_t n=0;
    for (unsigned l=0;l<2;l++) for (unsigned k=0;k<FS_WORK_COUNT;k++)
        n+=perf_work[l][k]-perf_gate_work[l][k];
    return n;
}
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
    if (perf_stall && perf_counting && !perf_stalled) {
        /* A 30 s stall that ends in an internal bound's expiry (as a
         * command's queue age does). fx-dosvm-beta1: no DOS request budget
         * is involved, so the guest's request itself has not expired. */
        perf_stalled=true; g_ticks+=30000;
        assert(!fs_request_check());
        return -VFS_ETIMEOUT;
    }
    return 0;
}
#define PERF_OK(expr) do { int result_=(expr); if (result_) { fprintf(stderr,"H57 DOSPERF %s = %d\n",#expr,result_); abort(); } } while (0)
static unsigned perf_free_census(void) {
    bool counting=perf_counting; perf_counting=false;
    unsigned free_clusters=0;
    for (unsigned c=2;c<perf_fat.clusters+2;c++) {
        uint32_t value; PERF_OK(fat_get_cluster(&perf_fat,c,&value));
        if (!value) free_clusters++;
    }
    perf_counting=counting; return free_clusters;
}
static struct blkdev *perf_source(void) {
    struct blkdev *p=durability_provider_open(&perf_space,&perf_id);
    durability_provider_buffer();
    durability_provider_read_cache();
    /* The volume ends where the validated base geometry does (fx-relbeta2). */
    struct partition part={.start=63,.count=p->capacity-63u};
    PERF_OK(blkpart_init(&perf_part,p,&part));
    struct blkdev *view=blkpart_device(&perf_part); view->logical=true; return view;
}
static struct blkdev *perf_open(void) {
    const char *seed=getenv("CIUKI_COPY_SEED");
    if (seed) perf_delay_seed=(uint32_t)strtoul(seed,0,0);
    /* FAT32 outer volume, as on the production system disk. */
    perf_disk=calloc(1048576,512); assert(perf_disk);
    uint8_t *b=perf_disk; b[0]=0xeb; b[1]=0x58; b[2]=0x90;
    memcpy(b+3,"CIUPERF ",8); fs_wr16(b+11,512); b[13]=8; fs_wr16(b+14,32); b[16]=2;
    fs_wr32(b+32,1048576); b[21]=0xf8; fs_wr32(b+36,1024);
    fs_wr32(b+44,2); fs_wr16(b+48,1); fs_wr16(b+50,6);
    b[66]=0x29; fs_wr32(b+67,0x640065); memcpy(b+71,"DOSPERF    ",11);
    memcpy(b+82,"FAT32   ",8); b[510]=0x55; b[511]=0xaa;
    memcpy(b+6*512,b,512);
    fs_wr32(b+512,0x41615252); fs_wr32(b+512+484,0x61417272);
    fs_wr32(b+512+488,0xffffffff); fs_wr32(b+512+492,3); fs_wr32(b+512+508,0xaa550000);
    memcpy(b+7*512,b+512,512);
    for (unsigned i=0;i<2;i++) {
        uint8_t *fat=b+(32+i*1024)*512;
        fs_wr32(fat,0x0ffffff8); fs_wr32(fat+4,0x0fffffff); fs_wr32(fat+8,0x0fffffff);
    }
    /* A fully owned interleaved file forces fragmented BASE/journal chains.
     * Multiple real titles append different outer files concurrently. A
     * freshly formatted, contiguous fixture hid their backward-seek cost. */
    unsigned clusters=(1048576u-2080u)/8u, occupied=0;
    for (unsigned c=4;c<clusters+2;c+=2) {
        for (unsigned f=0;f<2;f++)
            fs_wr32(b+(32+f*1024)*512+c*4,c+2<clusters+2 ? c+2 : 0x0fffffff);
        occupied++;
    }
    uint8_t *root=b+2080u*512u; memcpy(root,"FRAG    BIN",11); root[11]=0x20;
    fs_wr16(root+26,4); fs_wr32(root+28,occupied*4096u);
    perf_device=(struct blkdev){.read=perf_read,.write=perf_write,.flush=perf_flush,
        .capacity=1048576,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    PERF_OK(fat_mount(&perf_fat,&CACHE,&perf_device,0,1048576,true));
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
    if (perf_real_space) {
        /* Exact free-cluster census from the reported system image, with
         * the existing interleaved chains retained. No host/image copy. */
        uint64_t available; uint32_t cb;
        PERF_OK(fat_census_start(&perf_fat));
        bool known=false;
        while (!(fat_free_estimate(&perf_fat,&known),known)) assert(fat_census_step(&perf_fat,128)>=0);
        PERF_OK(vfs_free_space(&perf_table,2,&available,&cb)); assert(cb==4096);
        unsigned target=perf_exhaust ? 8192u : 34683u;
        assert(available/cb>target);
        int filler=vfs_open(&perf_table,"C:\\FRAG.BIN",VFS_READ|VFS_WRITE,VFS_DENY_ALL,0); assert(filler>=0);
        struct fat_entry entry; PERF_OK(vfs_handle_stat(&perf_table,filler,&entry,0));
        PERF_OK(vfs_pagefile_extend(&perf_table,filler,entry.size+(uint32_t)(available-(uint64_t)target*cb)));
        PERF_OK(vfs_close(&perf_table,filler));
        PERF_OK(vfs_free_space(&perf_table,2,&available,&cb));
        assert(available==(uint64_t)target*cb && perf_free_census()==target); perf_initial_free=target;
        printf("H57 SPACE initial_free=%u cluster_bytes=%u fragmented=1 quota=%u\n",
            target,cb,durability_provider_save()->quota);
    }
    if (perf_threaded) durability_provider_supervisor_start();
    return source;
}
static void perf_schedule(unsigned ms) {
    /* A runnable supervisor consumes a notification once, even when the
     * guest has postponed the idle deadline between PIT and dispatch. */
    durability_provider_tick(ms); durability_provider_poll();
}
static void perf_before_gate(void) {
    perf_delay();
    perf_gate_io=perf_ata_us; perf_gate_tick=g_ticks; perf_gate_written=IFS.stats.written_bytes;
    memcpy(perf_gate_work,perf_work,sizeof(perf_work));
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&perf_cpu_start);
}
static void perf_after_gate(void) {
    uint64_t wall=(g_ticks-perf_gate_tick)*1000u;
    if (wall>perf_wall_longest) perf_wall_longest=wall;
    uint64_t elapsed=(g_ticks-perf_gate_tick)*1000u+perf_ata_us-perf_gate_io;
    uint64_t work=perf_work_units();
    /* One us for each decoded FAT entry, metadata read, followed link,
     * provider sector and radix lookup, including hot-cache operations.
     * ATA transport is charged separately above. */
    elapsed+=work;
    if (elapsed>perf_longest) perf_longest=elapsed;
    if (IFS.stats.written_bytes>perf_gate_written) {
        struct timespec end; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&end);
        uint64_t cpu=(uint64_t)((int64_t)(end.tv_sec-perf_cpu_start.tv_sec)*1000000000+
            end.tv_nsec-perf_cpu_start.tv_nsec)/1000;
        uint64_t cost=work+perf_ata_us-perf_gate_io;
        if (cost>perf_work_longest) perf_work_longest=cost;
        if (perf_gate_written==65536) perf_low_cost=cost;
        if (perf_gate_written==10u*1024*1024) perf_high_cost=cost;
        printf("H57 WRITE offset=%llu bytes=%llu fat_reads=%llu dir_reads=%llu provider_reads=%llu index_lookups=%llu outer_walks=%llu inner_walks=%llu work_us=%llu model_us=%llu cpu_us=%llu\n",
            (unsigned long long)perf_gate_written,(unsigned long long)(IFS.stats.written_bytes-perf_gate_written),
            (unsigned long long)(perf_work[1][FS_WORK_FAT_READ]-perf_gate_work[1][FS_WORK_FAT_READ]),
            (unsigned long long)(perf_work[1][FS_WORK_DIR_READ]-perf_gate_work[1][FS_WORK_DIR_READ]),
            (unsigned long long)(perf_work[1][FS_WORK_PROVIDER]-perf_gate_work[1][FS_WORK_PROVIDER]),
            (unsigned long long)(perf_work[1][FS_WORK_INDEX]-perf_gate_work[1][FS_WORK_INDEX]),
            (unsigned long long)(perf_work[0][FS_WORK_CHAIN]-perf_gate_work[0][FS_WORK_CHAIN]),
            (unsigned long long)(perf_work[1][FS_WORK_CHAIN]-perf_gate_work[1][FS_WORK_CHAIN]),
            (unsigned long long)work,(unsigned long long)cost,(unsigned long long)cpu);
    }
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
        if (perf_no_kick) {
            assert(!durability_provider_notifications() && !durability_provider_runs());
            assert(perf_suppressed && perf_flushes && perf_commands);
            puts("H57 NOTIFY fallback=writer-drain assertions=complete");
        } else assert(durability_provider_notifications());
    }
    printf("H57 COST low_offset=65536 low_us=%llu high_offset=10485760 high_us=%llu max_write_us=%llu outer_fat=%u\n",
        (unsigned long long)perf_low_cost,(unsigned long long)perf_high_cost,
        (unsigned long long)perf_work_longest,perf_fat.type);
    if (perf_high_cost) {
        assert(perf_low_cost && perf_high_cost<=perf_low_cost*4);
        if (!perf_slow) assert(perf_work_longest<=2000000);
    }
    if (!perf_slow) assert(perf_longest<=2000000);
    if (perf_slow && !perf_stall) {
        assert(perf_slow_commits>=7 && perf_late_resumes>=6 && perf_longest>30000000);
        assert(!IFS.stats.failed && perf_longest<DOS_FILE_WRITE_LIMIT_US);
        printf("H57 PROGRESS slow_commits=%u commit_ms=6000 late_resumes=%u resume_ms=25000 longest_us=%llu result=complete\n",
            perf_slow_commits,perf_late_resumes,(unsigned long long)perf_longest);
    }
    if (perf_stall) {
        /* fx-dosvm-beta1: a 30 s storage stall is slowness, not a device
         * error. The guest's write waits (replayed after the internal bound)
         * and the copy completes with no INT 24h and no short write. */
        if (!(perf_stalled && stopped==0 && !IFS.stats.failed && !IFS.stats.critical && perf_wall_longest>=30000000))
            fprintf(stderr,"H57 stall stopped=%d failed=%u critical=%u reattempts=%u slow=%u longest=%llu\n",stopped,
                IFS.stats.failed,IFS.stats.critical,IFS.stats.reattempts,IFS.stats.slow,(unsigned long long)perf_wall_longest);
        assert(perf_stalled && stopped==0 && !IFS.stats.failed && !IFS.stats.critical && perf_wall_longest>=30000000);
        assert(!durability_provider_save()->failed && !durability_provider_save()->readonly && IFS.stats.slow);
        printf("H57 PROGRESS stalled_ms=30000 replayed=%u INT24=0 no_short_write=1 result=complete\n",IFS.stats.reattempts);
    }
    assert(perf_max_pending<=3584 && !durability_provider_save()->failed);
    if (stopped==0 && !perf_cut) {
        assert(perf_live_size==IFS.stats.written_bytes && !IFS.stats.critical);
        /* Fragmented outer FAT32 additionally publishes FSInfo hints.
         * Keep the original amplification bound and <=8 barriers/commit.
         * fx-dosvm-beta1: the stalled run rewrites its one frozen batch
         * (at most the 3,584-sector hard cap, in the same wire format). */
        uint64_t replay=perf_stall ? (uint64_t)3584*512*202/100 : 0;
        assert(perf_bytes<=(uint64_t)perf_live_size*202/100+replay && perf_flushes<=perf_commits*8);
        assert(perf_ata_us<=(uint64_t)perf_live_size*1000000/(1024*1024)+replay*1000000/(1024*1024));
        assert(durability_provider_save()->committed<=(uint64_t)perf_live_size*202/100);
    }
    if (perf_real_space) {
        uint64_t available; uint32_t cb;
        PERF_OK(vfs_free_space(&perf_table,2,&available,&cb));
        assert(available/cb==perf_free_census());
        printf("H57 SPACE final_free=%llu committed=%u payload=%llu cycles=%u full=%u\n",
            (unsigned long long)(available/cb),durability_provider_save()->committed,
            (unsigned long long)IFS.stats.written_bytes,perf_cap_drains,durability_provider_save()->full);
        assert(perf_cap_drains>=20 || perf_exhaust);
        if (perf_exhaust) {
            struct dos_save *s=durability_provider_save();
            /* Real ENOSPC may publish a completed prefix as a short write. */
            assert(stopped==1 && IFS.stats.failed<=1 && s->full && !s->failed && !s->readonly);
            /* Admission now refuses the next slice before mutation. The
             * remaining free clusters are promises for acknowledged data. */
            assert(available<=(uint64_t)perf_fat.capacity_reserved*cb+65536u);
            uint32_t frontier=s->committed;
            PERF_OK(vfs_delete(&perf_table,"C:\\FRAG.BIN"));
            PERF_OK(dos_file_volume_flush(&CVOL));
            assert(s->committed>frontier && !s->full && !s->failed && !s->frozen);
            puts("H57 SPACE exhaustion=ENOSPC freed_reservation=retry committed=1 full_cleared=1");
        } else {
            assert(stopped==0 && perf_initial_free==34683 && available);
            puts("H57 SPACE copy=60MiB amplification=bounded real_space=available");
        }
    }
    assert(perf_commit_max<=2000000);
    if (perf_hard_cap) {
        assert(perf_cap_hits && perf_cap_drains==perf_cap_hits &&
               perf_cap_pending>=3072 && perf_cap_pending<=3520 && (!IFS.stats.failed || perf_exhaust));
        printf("H57 CAPACITY hits=%u drained=%u hard_cap=%u supervisor_runs=%u ownership=released\n",
            perf_cap_hits,perf_cap_drains,perf_cap_pending,durability_provider_runs());
    }
    printf("H57 TOTAL commits=%u work_us=%llu commit_max_us=%llu\n",perf_commits,
        (unsigned long long)perf_total_work(),(unsigned long long)perf_commit_max);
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
/* fx-copyrace2: the journal bytes the run committed, read through the
 * provider before the abandon and again from the outer disk before the
 * replay. A replay that loses data then names its layer: committed bytes
 * that changed between the run and the replay (lost durability, or memory
 * corrupted outside the program: the run itself is deterministic), an
 * unchanged journal that validates short (journal format), or a complete
 * replay of a wrong inner state (inner FAT/IFS, e.g. a stale FAT window). */
static uint8_t *perf_journal;
static uint32_t perf_journal_bytes;
static void perf_journal_keep(void) {
    struct dos_save *s=durability_provider_save();
    perf_journal_bytes=s->committed; free(perf_journal);
    perf_journal=malloc(perf_journal_bytes ? perf_journal_bytes : 1); assert(perf_journal);
    for (uint32_t at=0,n;at<perf_journal_bytes;at+=n) {
        n=perf_journal_bytes-at>65536u ? 65536u : perf_journal_bytes-at;
        PERF_OK(s->io.read(s->io.arg,at,perf_journal+at,n));
    }
}
static void perf_journal_check(void) {
    char path[DOS_SAVE_PATH];
    snprintf(path,sizeof(path),"%s\\G%uK%u%s.COW",DOS_SAVE_ROOT,perf_id.game,perf_id.kernel,perf_id.base);
    int h=vfs_open(&perf_table,path,VFS_READ,VFS_DENY_NONE,0); assert(h>=0);
    uint8_t *disk=malloc(perf_journal_bytes ? perf_journal_bytes : 1); assert(disk);
    size_t done=0; PERF_OK(__real_vfs_read(&perf_table,h,disk,perf_journal_bytes,&done)); PERF_OK(vfs_close(&perf_table,h));
    unsigned bytes=0,bits=0; int64_t first=-1;
    for (uint32_t i=0;i<done;i++) if (disk[i]!=perf_journal[i]) {
        if (first<0) first=i;
        bytes++; bits+=(unsigned)__builtin_popcount((unsigned)(disk[i]^perf_journal[i]));
    }
    if (first>=0)
        fprintf(stderr,"H57 JOURNAL changed first_offset=%lld written=%02x replayed=%02x\n",(long long)first,perf_journal[first],disk[first]);
    uint8_t digest[32]; sha256(perf_journal,perf_journal_bytes,digest);
    printf("H57 JOURNAL committed=%u readable=%zu changed_bytes=%u changed_bits=%u sha256=",perf_journal_bytes,done,bytes,bits);
    for (unsigned i=0;i<32;i++) printf("%02x",digest[i]);
    putchar('\n'); fflush(stdout);
    assert(done==perf_journal_bytes && !bytes); /* the replay input is what the run committed */
    free(disk);
}
/* fx-copyrace3: a replay that validated less of an unchanged journal. The
 * replay truncated the file to what it validated; write back the committed
 * bytes it was given and replay them again from a fresh provider. A full
 * second replay of the same bytes means the first one read something else
 * (transient); a second short replay is a deterministic journal defect. */
static void perf_replay_retry(uint32_t first) {
    durability_provider_close();
    char path[DOS_SAVE_PATH];
    snprintf(path,sizeof(path),"%s\\G%uK%u%s.COW",DOS_SAVE_ROOT,perf_id.game,perf_id.kernel,perf_id.base);
    int h=vfs_open(&perf_table,path,VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(h>=0);
    uint64_t pos; size_t done=0; PERF_OK(vfs_seek(&perf_table,h,0,VFS_SEEK_SET,&pos));
    PERF_OK(__real_vfs_write(&perf_table,h,perf_journal,perf_journal_bytes,&done)); assert(done==perf_journal_bytes);
    PERF_OK(vfs_commit(&perf_table,h)); PERF_OK(vfs_close(&perf_table,h));
    (void)perf_source();
    uint32_t second=durability_provider_save()->committed;
    printf("H57 REPLAY retry first=%u second=%u committed=%u class=%s\n",first,second,perf_journal_bytes,
        second>=perf_journal_bytes ? "transient" : "deterministic");
    fflush(stdout);
}
static void perf_cleanup(void) {
    /* No final journal commit on the cut: abandon the logical mount and
     * discard the outer cache, then replay the actually written prefix. */
    perf_counting=false;
    if (stopped==0 && !perf_pakread) perf_journal_keep();
    durability_provider_close();
    perf_delay();
    vfs_table_destroy(&perf_table); vfs_destroy(&perf_space); cache_destroy(&CACHE);
    if (stopped!=0 || perf_pakread) {
        if (perf_pakread_late) assert(perf_pakread_expired);
        if (perf_pakread) printf("H57 PAKREAD late=%u expired=%u base_blocks=%u max_chain=%llu max_fat=%llu\n",
            perf_pakread_late,perf_pakread_expired,pakread_blocks,
            (unsigned long long)pakread_chain_max,(unsigned long long)pakread_fat_max);
        if (perf_pakread) printf("H57 CHAINCACHE requests=%llu steps=%llu max_steps=%llu backing=interleaved-clusters\n",
            (unsigned long long)pakread_requests,(unsigned long long)pakread_steps,
            (unsigned long long)pakread_steps_max);
        if (perf_pakread) {
            printf("H57 CHAINCACHE hot_windows=%u hot_requests=%llu hot_steps=%llu hot_max=%llu exact=%u\n",
                pakread_hot_windows,(unsigned long long)pakread_hot_requests,
                (unsigned long long)pakread_hot_steps,(unsigned long long)pakread_hot_max,pakread_exact);
            assert(!pakread_hot && pakread_hot_windows==4 && pakread_hot_requests>=960);
        }
        free(perf_disk); return;
    }
    unsigned pages=512u*1024*1024/4096;
    PERF_OK(cache_init(&CACHE,cache_initial_bytes(pages,pages-4096,4096)));
    PERF_OK(fat_mount(&perf_fat,&CACHE,&perf_device,0,1048576,true));
    vfs_init(&perf_space); PERF_OK(vfs_attach(&perf_space,2,&perf_fat)); PERF_OK(vfs_table_init(&perf_space,&perf_table,2));
    perf_journal_check();
    struct blkdev *view=perf_source();
    uint32_t validated=durability_provider_save()->committed;
    printf("H57 REPLAY validated=%u committed=%u\n",validated,perf_journal_bytes); fflush(stdout);
    if (validated<perf_journal_bytes) perf_replay_retry(validated);
    free(perf_journal); perf_journal=0;
    assert(validated>=perf_journal_bytes); /* an unchanged journal replays every commit */
    PERF_OK(dos_file_volume_open(&CVOL,&CACHE,view,true)); durability_provider_bind(&CVOL);
    struct fat_entry entry; PERF_OK(vfs_stat(&CVOL.table,"C:\\GROW.DAT",&entry)); perf_committed_size=entry.size;
    assert(entry.size && entry.size<=perf_live_size);
    if (perf_cut) assert(entry.size<perf_live_size); else assert(entry.size==perf_live_size);
    int h=vfs_open(&CVOL.table,"C:\\GROW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(h>=0);
    uint8_t data[4096]; size_t done; unsigned at=0, bad=0, run=0;
    int value=-1;
    while (at<entry.size) {
        memset(data,0xcc,sizeof(data));
        PERF_OK(vfs_read(&CVOL.table,h,data,sizeof(data),&done)); assert(done);
        for (unsigned i=0;i<done;i++) {
            int next=data[i]==0x5a ? -1 : data[i];
            if (next!=value) {
                if (value>=0) fprintf(stderr,"H57 DATA mismatch offsets=[%u,%u) actual=%02x expected=5a\n",run,at+i,value);
                run=at+i; value=next;
            }
            bad+=next>=0;
            if (data[i]!=0x5a && bad==1) { /* fx-copyrace: journal attribution of the first mismatch */
                unsigned offset=at+i,cb=CVOL.fat.spc*512u;
                uint32_t cluster=entry.first;
                for (unsigned j=0;j<offset/cb;j++)
                    PERF_OK(fat_get_cluster(&CVOL.fat,cluster,&cluster));
                uint32_t lba=63u+CVOL.fat.data_sector+(cluster-2u)*CVOL.fat.spc+(offset%cb)/512u;
                struct dos_save *save=durability_provider_save();
                uint32_t record=save->index[lba/1024u] ? save->index[lba/1024u][lba%1024u] : 0;
                uint8_t sector[512]; int error=dos_save_read(save,lba,sector);
                int journal=error ? -1 : sector[offset%512u];
                unsigned batch=0;
                for (uint32_t pos=512;record && pos<record;) {
                    PERF_OK(save->io.read(save->io.arg,pos,sector,512));
                    if (!memcmp(sector,"CSCOM01",8)) { batch++; pos+=512; }
                    else pos+=1024;
                }
                fprintf(stderr,"H57 COPY mismatch offset=%u expected=5a actual=%02x lba=%u record=%u batch=%u journal_byte=%x committed=%u\n",
                    offset,data[i],lba,record ? record-512u : 0,batch,journal,save->committed);
            }
        }
        at+=(unsigned)done;
    }
    if (value>=0) fprintf(stderr,"H57 DATA mismatch offsets=[%u,%u) actual=%02x expected=5a\n",run,at,value);
    fprintf(stderr,"H57 DATA checked=%u mismatched=%u\n",at,bad);
    assert(!bad);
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
