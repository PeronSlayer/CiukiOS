/* Production bridge + native FAT/VFS, fake guest memory/time/block transport.
 * No Python filesystem model, guest boot, QEMU or hardware claim.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/vm/dos_file_hook.h"
#include "../../src/kernel/vm/dos_file_volume.h"
#include "../../src/kernel/vm/dos_unified_ifs.h"
#include "../../src/kernel/vm/dos_conformance_fixture.h"
#include "../../src/kernel/fs/native_namespace.h"
#include <assert.h>
#include <stdio.h>
#include <inttypes.h>
#include <stdarg.h>
#include <time.h>
static char ifs_failure_log[256];
static unsigned ifs_failure_logs;
void klog(const char *fmt,...) {
    if (strncmp(fmt,"[dosvm] ifs-fail ",17)) return;
    va_list ap; va_start(ap,fmt); vsnprintf(ifs_failure_log,sizeof(ifs_failure_log),fmt,ap); va_end(ap);
    ifs_failure_logs++;
}
#include "dos/native_rw_fault.inc"
static unsigned checks;
static unsigned allocation_calls,allocation_fail,allocations_live;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void *__real_aligned_alloc(size_t,size_t);
void __real_free(void *);
static bool allocation_fault(void) { return __atomic_add_fetch(&allocation_calls,1,__ATOMIC_RELAXED)==allocation_fail; }
void *__wrap_malloc(size_t n) { if (allocation_fault()) return 0; void *p=__real_malloc(n); if (p) __atomic_add_fetch(&allocations_live,1,__ATOMIC_RELAXED); return p; }
void *__wrap_calloc(size_t n,size_t m) { if (allocation_fault()) return 0; void *p=__real_calloc(n,m); if (p) __atomic_add_fetch(&allocations_live,1,__ATOMIC_RELAXED); return p; }
void *__wrap_aligned_alloc(size_t align,size_t n) { if (allocation_fault()) return 0; void *p=__real_aligned_alloc(align,n); if (p) __atomic_add_fetch(&allocations_live,1,__ATOMIC_RELAXED); return p; }
void __wrap_free(void *p) { if (p) { unsigned live=__atomic_fetch_sub(&allocations_live,1,__ATOMIC_RELAXED); assert(live); } __real_free(p); }
#define CHECK(x) do { __atomic_add_fetch(&checks,1,__ATOMIC_RELAXED); if (!(x)) { fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
static struct dos_file bridge;
static struct vfs space;
static struct block_cache cache;
static struct fat_volume volume;
static struct vfs_table table,native_table;
static uint8_t disk[8192*512],guest[0x110000];
static uint64_t wall_time,monitor_time;
static unsigned reads,writes,barriers,fail_read,fail_write,callbacks,aborts,pins;
static uint64_t callback_token;
static uint32_t fail_lba;
static uint64_t fail_write_lba=UINT64_MAX; /* fx-dosclose round 2: a sector that never takes a write */
static bool setup_write_faults;            /* fx-dosclose round 2: the storage service's cache policy */
static unsigned fixture_generation=48, resident_allocations;
static bool cancel_request;
static bool provider_revoked;
static bool stop_on_read;
static unsigned io_calls,io_fault,io_stop,flush_fault;
static bool io_tracking,transport_hold,legacy_volume_claim;
/* fx-fatalias: a power cut lands one whole sector, then the provider stays
 * offline through DOS error handling. Reads resume only for cold recovery. */
static unsigned rename_events,rename_cut_at;
static bool rename_tracking,rename_power_lost;
static void (*rename_live_write)(uint64_t);
static int (*rename_stop_write)(uint64_t);
static pthread_mutex_t disk_lock=PTHREAD_MUTEX_INITIALIZER;
static int rename_event(void) {
    if (rename_tracking && ++rename_events==rename_cut_at) { rename_power_lost=true; return -FS_EIO; }
    return 0;
}
bool px_volume_busy(struct vfs *v,struct fat_volume *fat) { (void)v; (void)fat; return legacy_volume_claim; }
static int fault_io(void) {
    if (!io_tracking) return 0;
    unsigned n=++io_calls;
    if (n==io_stop) cancel_request=true;
    return n==io_fault ? -FS_EIO : 0;
}
static int block_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *buf) {
    if (rename_power_lost) return -FS_EIO;
    CHECK(!blkdev_range(dev,lba,count)); __atomic_add_fetch(&reads,1,__ATOMIC_RELAXED);
    __atomic_add_fetch(&wall_time,3,__ATOMIC_RELAXED); __atomic_add_fetch(&monitor_time,1,__ATOMIC_RELAXED);
    if (fail_lba && lba<=fail_lba && count>fail_lba-lba) { fail_lba=0; return -FS_EIO; }
    if (transport_hold) {
        const struct vfs_request *r=fs_request_current(); CHECK(r);
        while (!blk_request_interrupted()) r->pause(r->arg);
        return fs_request_check();
    }
    int fault=fault_io(); if (fault) return fault;
    if (fail_read && !--fail_read) return -FS_EIO;
    pthread_mutex_lock(&disk_lock); memcpy(buf,disk+lba*512,(size_t)count*512); pthread_mutex_unlock(&disk_lock);
    if (stop_on_read) { stop_on_read=false; cancel_request=true; }
    return 0;
}
static int block_write(struct blkdev *dev,uint64_t lba,uint32_t count,const void *buf) {
    if (rename_power_lost) return -FS_EIO;
    if (provider_revoked) { writes++; return -FS_EACCES; }
    CHECK(!blkdev_range(dev,lba,count)); __atomic_add_fetch(&writes,1,__ATOMIC_RELAXED);
    __atomic_add_fetch(&wall_time,3,__ATOMIC_RELAXED); __atomic_add_fetch(&monitor_time,1,__ATOMIC_RELAXED);
    int fault=fault_io(); if (fault) return fault;
    if (fail_write && !--fail_write) return -FS_EIO;
    if (lba<=fail_write_lba && count>fail_write_lba-lba) return -FS_EIO;
    for (unsigned i=0;i<count;i++) {
        pthread_mutex_lock(&disk_lock); memcpy(disk+(lba+i)*512,(const uint8_t *)buf+i*512,512); pthread_mutex_unlock(&disk_lock);
        if (rename_live_write) rename_live_write(lba+i);
        if (rename_stop_write) { int e=rename_stop_write(lba+i); if (e) return e; }
        int e=rename_event(); if (e) return e;
    }
    return 0;
}
static int block_flush(struct blkdev *dev) {
    (void)dev; if (rename_power_lost) return -FS_EIO;
    barriers++; int e=fault_io(); if (e) return e;
    return flush_fault && !--flush_fault ? -FS_EIO : rename_event();
}
static struct blkdev device={.read=block_read,.write=block_write,.flush=block_flush,
    .capacity=8192,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.logical=true};
static bool memory_check(void *arg,uint32_t linear,size_t n,bool write) {
    (void)arg; pins++;
    if (write && linear>=0xf0000 && linear<0x100000) return false;
    return linear<0x10fff0 && n<=0x10fff0-linear && !(linear<=0xf0000 && n>0xf0000-linear);
}
static void memory_read(void *arg,uint32_t linear,void *buf,size_t n) { (void)arg; CHECK(linear+n<=sizeof(guest)); for (size_t i=0;i<n;i++) ((uint8_t *)buf)[i]=guest[bridge.a20 ? linear+i : (linear+i)&0xfffff]; }
static void memory_write(void *arg,uint32_t linear,const void *buf,size_t n) { (void)arg; CHECK(linear+n<=sizeof(guest)); for (size_t i=0;i<n;i++) guest[bridge.a20 ? linear+i : (linear+i)&0xfffff]=((const uint8_t *)buf)[i]; }
static void memory_release(void *arg) { (void)arg; pins=0; }
static uint64_t wall(void *arg) { (void)arg; return __atomic_load_n(&wall_time,__ATOMIC_RELAXED); }
static uint64_t monitor(void *arg) { (void)arg; return __atomic_load_n(&monitor_time,__ATOMIC_RELAXED); }
static void pause_time(void *arg) { (void)arg; __atomic_add_fetch(&wall_time,1000,__ATOMIC_RELAXED); }
static uint8_t critical_flags_seen,critical_cause_seen;
static bool critical_close_expected; /* fx-dosclose cases: Retry may be absent */
static bool critical(void *arg,uint64_t token,const struct dos_file_frame *f,uint8_t flags,uint8_t cause) {
    /* Fail is always allowed; Retry too, except for a close that already
     * released its handle (fx-dosclose). */
    (void)arg; CHECK(f->ax && (flags&0x08) && ((flags&0x10) || critical_close_expected) && cause<18); CHECK(!pins);
    CHECK(!space.active && !space.reserved); callback_token=token; callbacks++;
    critical_flags_seen=flags; critical_cause_seen=cause; return true;
}
static void abort_process(void *arg,uint16_t psp) { (void)arg; CHECK(psp==bridge.owning); aborts++; }
static bool fixture_stopped(void *arg) { (void)arg; return cancel_request; }
static struct dos_file_ops ops={memory_check,memory_read,memory_write,memory_release,wall,monitor,pause_time,critical,abort_process,fixture_stopped,0,0,1};
static void format(void) {
    memset(disk,0,sizeof(disk)); uint8_t *b=disk;
    b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIUKI49 ",8);
    fs_wr16(b+11,512); b[13]=1; fs_wr16(b+14,1); b[16]=2;
    fs_wr16(b+17,512); fs_wr16(b+19,8192); b[21]=0xf8; fs_wr16(b+22,32);
    fs_wr16(b+24,32); fs_wr16(b+26,4); b[38]=0x29; fs_wr32(b+39,0x490049);
    memcpy(b+43,"CIUKIDOS   ",11); memcpy(b+54,"FAT16   ",8); b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(disk+(1+i*32)*512,0xfff8); fs_wr16(disk+(1+i*32)*512+2,0xffff); }
    memcpy(disk+65*512,"CIUKIDOS   ",11); disk[65*512+11]=FAT_ATTR_VOLUME;
}
static struct dos_file_far expanded(unsigned psp) { return (struct dos_file_far){0,(uint16_t)(psp+0x100)}; }
static void setup(void) {
    format(); memset(guest,0xa7,sizeof(guest));
    OK(cache_init(&cache,65536));
#ifdef CACHE_WRITE_ATTEMPTS
    cache.write_faults=setup_write_faults;
#else
    if (setup_write_faults) fprintf(stderr,"fx-dosclose round 2: no write-fault policy in these sources\n");
#endif
    OK(fat_mount(&volume,&cache,&device,0,8192,true));
    CHECK(volume.mounted && !volume.readonly && volume.type==16);
    vfs_init(&space); OK(vfs_attach(&space,2,&volume));
    OK(vfs_table_init(&space,&table,2)); OK(vfs_table_init(&space,&native_table,2));
    dos_file_init(&bridge,1,++fixture_generation,&ops);
    struct dos_file_binding binding={{0,0x8000},{0,0x8100},{0,0x8200},{0,0x8300},0x30,128,
        {0x1050,0xf000},{0,0x8400},{0,0x8500},{0,0x8600},{0x10,0x8600}};
    fs_wr16(guest+0x24*4,0x1234); fs_wr16(guest+0x24*4+2,0x7000);
    OK(dos_file_bind(&bridge,&binding)); OK(dos_file_map(&bridge,2,&table,2,false));
    OK(dos_file_map(&bridge,3,&table,2,true));
    static const char *names[]={"CON","AUX","PRN","NUL"};
    for (unsigned i=0;i<4;i++) {
        uint32_t at=0x87000+0x20*i; memset(guest+at,0,18); fs_wr16(guest+at+4,0x8000);
        memcpy(guest+at+10,names[i],strlen(names[i]));
        OK(dos_file_register_device(&bridge,names[i],(struct dos_file_far){(uint16_t)(0x20*i),0x8700},i==3 ? 0x84 : 0x83));
    }
    OK(dos_file_register_dpb(&bridge,2,(struct dos_file_far){0,0x8800}));
    OK(dos_file_register_dpb(&bridge,3,(struct dos_file_far){0x40,0x8800}));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PSP_CREATE,0x2000,0,expanded(0x2000)));
    CHECK(guest[0x20018]==0 && guest[0x2001c]==4 && guest[0x2001d]==255);
    CHECK(fs_rd16(guest+0x20032)==20 && fs_rd16(guest+0x82004)==128);
    CHECK(fs_rd16(guest+0x81004)==0 && fs_rd16(guest+0x81006)==0x8200);
    CHECK(fs_rd16(guest+0x82006+7)==0 && fs_rd16(guest+0x82006+9)==0x8700);
    CHECK(!memcmp(guest+0x82006+59*3+0x20,"AUX        ",11));
    CHECK(!memcmp(guest+0x82006+59*4+0x20,"PRN        ",11));
}
static void teardown(void) {
    dos_file_cancel(&bridge); CHECK(!pins);
    vfs_table_destroy(&table); vfs_table_destroy(&native_table); OK(vfs_detach(&space,2));
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) CHECK(!space.descriptions[i].refs);
    for (unsigned i=0;i<VFS_NODES;i++) CHECK(!space.nodes[i].refs);
    for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) CHECK(!space.range_locks[i].description);
    vfs_destroy(&space); cache_destroy(&cache); CHECK(!fs_host_contig_live);
}
static struct dos_file_frame frame(unsigned ax) {
    return (struct dos_file_frame){(uint16_t)ax,0xb1b1,0xc2c2,0xd3d3,0x5000,0x5000,0x6161,0x7171,0x8181,0x0ed4,0x1000,0x1234,0x6000,0x8000};
}
static struct dos_file_frame call(struct dos_file_frame f) {
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_DONE); CHECK(!pins); return f;
}
static void path_set(const char *s) { CHECK(strlen(s)<1024); strcpy((char *)guest+0x50100,s); }
static struct dos_file_frame path_call(unsigned ax,const char *s) {
    path_set(s); struct dos_file_frame f=frame(ax); f.dx=0x100; f.cx=0; return call(f);
}
static unsigned create_file(const char *s) {
    struct dos_file_frame f=path_call(0x3c00,s); CHECK(!(f.flags&1)); return f.ax;
}
static void close_file(unsigned h) { struct dos_file_frame f=frame(0x3e00); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1)); }
static struct dos_file_frame seek_file(unsigned h,unsigned origin,int32_t position) {
    struct dos_file_frame f=frame(0x4200|origin); f.bx=(uint16_t)h; f.cx=(uint16_t)((uint32_t)position>>16); f.dx=(uint16_t)position; return call(f);
}
static struct dos_file_frame transfer_file(unsigned ax,unsigned h,unsigned count) {
    struct dos_file_frame f=frame(ax); f.bx=(uint16_t)h; f.cx=(uint16_t)count; f.dx=0x400; return call(f);
}
static void frame_tests(void) {
    unsigned served[]={0x0d,0x0e,0x19,0x1a,0x1b,0x1c,0x2f,0x36,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x40,0x41,0x42,0x43,0x44,0x45,0x46,0x47,0x4e,0x4f,0x56,0x57,0x59,0x5a,0x5b,0x5c,0x60,0x67,0x68,0x6c};
    for (unsigned i=0;i<sizeof(served)/sizeof(served[0]);i++) CHECK(dos_file_serves(0x21,(uint16_t)(served[i]<<8)));
    unsigned chained[]={0x2500,0x3500,0x2600,0x3100,0x4800,0x4900,0x4a00,0x4b00,0x4c00,0x4d00,0x3400,0x5000,0x5100,0x5200,0x5500,0x6200,0xf100,0x1800,0x4302,0x5702,0x5c02,0x6c01};
    uint8_t stack[32]; memcpy(stack,guest+0x68000,32);
    for (unsigned i=0;i<sizeof(chained)/sizeof(chained[0]);i++) {
        struct dos_file_frame f=frame(chained[i]),saved=f;
        CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_CHAIN); CHECK(!memcmp(&f,&saved,sizeof(f)));
        CHECK(!memcmp(stack,guest+0x68000,32));
    }
    for (unsigned origin=0;origin<=DOS_FILE_HOOK;origin++) {
        struct dos_file_frame f=frame(0x1900),saved=f;
        enum dos_file_result r=dos_file_dispatch(&bridge,&f,(enum dos_file_origin)origin,0x21);
        CHECK(r==DOS_FILE_DONE); saved.ax=0x1902;
        CHECK(!memcmp(&f,&saved,sizeof(f)));
    }
    struct dos_file_frame f=frame(0x3f00),saved=f; f.bx=0; saved=f;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_CHAIN); CHECK(!memcmp(&f,&saved,sizeof(f)));
    f=frame(0x4402); f.bx=0; saved=f;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_CHAIN); CHECK(!memcmp(&f,&saved,sizeof(f)));
    f=frame(0x1100); saved=f; CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x2f)==DOS_FILE_CHAIN); CHECK(!memcmp(&f,&saved,sizeof(f)));
    puts("H49-01 frame/selection: PASS (direct origins; live monitor binding remains separate)");
}
static void state_tests(void) {
    struct dos_file_frame f=frame(0x6700); f.bx=232; f=call(f); CHECK(!(f.flags&1));
    CHECK(fs_rd16(guest+0x20032)==232 && fs_rd16(guest+0x20036)==0x2100);
    unsigned h=create_file("C:/STATE.DAT"); CHECK(h==5); unsigned sft=guest[0x21000+h];
    CHECK(fs_rd16(guest+0x82006+59*sft)==1);
    CHECK(fs_rd16(guest+0x82006+59*sft+7)==0 && fs_rd16(guest+0x82006+59*sft+9)==0x8800);
    f=frame(0x4500); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1) && f.ax==6);
    CHECK(fs_rd16(guest+0x82006+59*sft)==2);
    close_file(6);
    uint8_t saved=guest[0x21000+h]; guest[0x21000+h]=127;
    f=transfer_file(0x4000,h,0); CHECK((f.flags&1) && f.ax==6); guest[0x21000+h]=saved;
    unsigned before=writes; path_set("C:/FORGED.DAT"); f=frame(0x3c00); f.dx=0xfffd; f.ds=0xffff;
    f=call(f); CHECK((f.flags&1) && f.ax==87 && before==writes);
    bridge.a20=false; f=frame(0x3c00); f.ds=0xffff; f.dx=0x20; f=call(f); CHECK(f.flags&1); bridge.a20=true;
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    CHECK(bridge.selected==0x2000 && bridge.owning==0x2000);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_COMMIT,0x3000,0,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PSP_SELECT,0x2000,0,expanded(0x2000)));
    CHECK(bridge.owning==0x3000 && fs_rd16(guest+0x86000)==0x2000 && fs_rd16(guest+0x8001c)==0x3000);
    CHECK(fs_rd16(guest+0x82006+59*sft)==2);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_ROLLBACK,0x3000,0,expanded(0x3000)));
    CHECK(bridge.selected==0x2000 && fs_rd16(guest+0x82006+59*sft)==1);
    memcpy(guest+0x22000,guest+0x21000,232); fs_wr16(guest+0x20034,0); fs_wr16(guest+0x20036,0x2200);
    f=call(frame(0x1900)); CHECK(!(f.flags&1) && bridge.process[0].jft.seg==0x2200);
    close_file(h); f=frame(0x6700); f.bx=20; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x6700); f.bx=233; f=call(f); CHECK((f.flags&1) && f.ax==4);
    f=frame(0x6700); f.bx=232; f=call(f); CHECK(!(f.flags&1));
    h=create_file("C:/CAPACITY.DAT"); memset(guest+0x50400,0x43,17);
    f=transfer_file(0x4000,h,17); CHECK(!(f.flags&1)); close_file(h);
    unsigned opened[64];
    for (unsigned i=0;i<64;i++) { f=path_call(0x3d42,"C:/CAPACITY.DAT"); CHECK(!(f.flags&1)); opened[i]=f.ax; }
    before=writes; f=path_call(0x3c00,"C:/CAPACITY.DAT"); CHECK((f.flags&1) && f.ax==4 && writes==before);
    struct fat_entry cap; OK(vfs_stat(&native_table,"C:/CAPACITY.DAT",&cap)); CHECK(cap.size==17);
    for (unsigned i=0;i<64;i++) close_file(opened[i]);
    h=create_file("C:/DUPCAP.DAT");
    for (unsigned i=0;i<226;i++) { f=frame(0x4500); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1)); }
    f=frame(0x4500); f.bx=(uint16_t)h; f=call(f); CHECK((f.flags&1) && f.ax==4);
    for (unsigned i=5;i<232;i++) close_file(i);
    for (unsigned i=0;i<123;i++) { f=path_call(0x3d42,"NUL"); CHECK(!(f.flags&1) && f.ax==i+5); }
    before=writes; f=path_call(0x3d42,"NUL"); CHECK((f.flags&1) && f.ax==4 && before==writes);
    for (unsigned i=5;i<128;i++) close_file(i);
    f=frame(0x6700); f.bx=20; f=call(f); CHECK(!(f.flags&1));
    h=create_file("C:/LIFETIME.DAT"); sft=guest[0x20018+h];
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_ROLLBACK,0x3000,0,expanded(0x3000)));
    CHECK(fs_rd16(guest+0x82006+59*sft)==1);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_COMMIT,0x3000,0,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_TSR,0x3000,0,expanded(0x3000)));
    CHECK(bridge.selected==0x2000 && bridge.process[1].resident && fs_rd16(guest+0x82006+59*sft)==2);
    guest[0x30018+h]=127; /* Teardown uses trusted ownership despite a forged guest JFT. */
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PROCESS_EXIT,0x3000,0,expanded(0x3000)));
    CHECK(fs_rd16(guest+0x82006+59*sft)==1); close_file(h);
    f=path_call(0x3dc2,"C:/LIFETIME.DAT"); CHECK(!(f.flags&1)); h=f.ax;
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    CHECK(guest[0x30018+h]==255);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_ROLLBACK,0x3000,0,expanded(0x3000))); close_file(h);
    puts("H49-02 state: PASS checked expansion, repoint validation, dup, EXEC rollback, guards");
}
static void mutation_tests(void) {
    unsigned h=create_file("C:/MUTATE.DAT"); memset(guest+0x50400,0x6d,128);
    struct dos_file_frame f=transfer_file(0x4000,h,128); CHECK(!(f.flags&1) && f.ax==128);
    f=seek_file(h,0,0); CHECK(!(f.flags&1)); memset(guest+0x50400,0,129);
    f=transfer_file(0x3f00,h,129); CHECK(!(f.flags&1) && f.ax==128 && guest[0x50400]==0x6d);
    f=transfer_file(0x3f00,h,1); CHECK(!(f.flags&1) && f.ax==0);
    f=seek_file(h,0,64); CHECK(!(f.flags&1)); f=transfer_file(0x4000,h,0); CHECK(!(f.flags&1));
    struct fat_entry ent; OK(vfs_stat(&native_table,"C:/MUTATE.DAT",&ent)); CHECK(ent.size==64);
    f=seek_file(h,0,512); CHECK(!(f.flags&1)); f=transfer_file(0x4000,h,0); CHECK(!(f.flags&1));
    OK(vfs_stat(&native_table,"C:/MUTATE.DAT",&ent)); CHECK(ent.size==512);
    f=seek_file(h,1,-513); CHECK(!(f.flags&1) && f.ax==65535 && f.dx==65535);
    f=transfer_file(0x3f00,h,1); CHECK((f.flags&1) && f.ax==5);
    f=seek_file(h,0,0); CHECK(!(f.flags&1));
    f=frame(0x5701); f.bx=(uint16_t)h; f.cx=0x6421; f.dx=0x5d53; f=call(f); CHECK(!(f.flags&1)); close_file(h);
    f=path_call(0x3d40,"C:/MUTATE.DAT"); CHECK(!(f.flags&1)); h=f.ax;
    f=frame(0x5700); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1) && f.cx==0x6421 && f.dx==0x5d53); close_file(h);
    f=path_call(0x5b00,"C:/MUTATE.DAT"); CHECK((f.flags&1) && f.ax==80);
    f=frame(0x5900); f.bx=0; f=call(f); CHECK(f.ax==80 && (f.bx>>8)==12);
    f=path_call(0x3900,"C:/DIR"); CHECK(!(f.flags&1));
    f=path_call(0x5600,"C:/MUTATE.DAT"); /* invalid output string must fail without rename */
    CHECK(f.flags&1);
    path_set("C:/MUTATE.DAT"); strcpy((char *)guest+0x50200,"C:/DIR/MOVED.DAT");
    f=frame(0x5600); f.dx=0x100; f.di=0x200; f=call(f); CHECK(!(f.flags&1));
    OK(vfs_stat(&native_table,"C:/DIR/MOVED.DAT",&ent));
    /* A fresh uppercase create has no LFN and occupies slot 2. INT 21h
     * AH=56h must relocate when '..' blocks the required LFN prefix. */
    f=path_call(0x3900,"C:/GROW"); CHECK(!(f.flags&1));
    h=create_file("C:/GROW/README.TXT"); close_file(h);
    OK(vfs_stat(&native_table,"C:/GROW/README.TXT",&ent)); CHECK(ent.index==2 && !ent.lfn_count);
    path_set("C:/GROW/README.TXT"); strcpy((char *)guest+0x50200,"C:/GROW/Readme.txt");
    f=frame(0x5600); f.dx=0x100; f.di=0x200; f=call(f); CHECK(!(f.flags&1));
    OK(vfs_stat(&native_table,"C:/GROW/Readme.txt",&ent));
    CHECK(ent.index!=2 && ent.lfn_count==1 && !strcmp(ent.name,"Readme.txt") && !strcmp(ent.alias,"README.TXT"));
    OK(vfs_stat(&native_table,"C:/GROW/..",&ent));
    path_set("C:/EXTENDED.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0x11; f=call(f);
    CHECK(!(f.flags&1) && f.cx==2); close_file(f.ax);
    path_set("C:/EXTENDED.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0x11; f=call(f);
    CHECK(!(f.flags&1) && f.cx==1); close_file(f.ax);
    f=frame(0x6c00); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0x12; f=call(f); CHECK(!(f.flags&1) && f.cx==3); close_file(f.ax);
    f=path_call(0x3b00,"C:/DIR"); CHECK(!(f.flags&1));
    f=frame(0x4700); f.dx=0; f.si=0x300; f=call(f); CHECK(!(f.flags&1) && f.ax==0x0100 && !strcmp((char *)guest+0x50300,"DIR"));
    f=path_call(0x3b00,"C:/"); CHECK(!(f.flags&1));
    f=frame(0x6c00); path_set("C:/EXTENDED.DAT"); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0; f=call(f); CHECK((f.flags&1) && f.ax==80);
    path_set("C:/NEVER.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0; f=call(f); CHECK((f.flags&1) && f.ax==2);
    path_set("C:/UNIQUE.DAT"); f=frame(0x5b00); f.dx=0x100; f.cx=0; f=call(f); CHECK(!(f.flags&1)); close_file(f.ax);
    path_set("C:/DIR/"); f=frame(0x5a00); f.dx=0x100; f.cx=0; f=call(f); CHECK(!(f.flags&1));
    CHECK(!strncmp((char *)guest+0x50100,"C:\\DIR\\",7) && strlen((char *)guest+0x50100)==15); close_file(f.ax);
    f=frame(0x6000); path_set("C:/DIR/../UNIQUE.DAT"); f.si=0x100; f.di=0x300; f=call(f);
    CHECK(!(f.flags&1) && !strcmp((char *)guest+0x50300,"C:\\UNIQUE.DAT"));
    f=path_call(0x3900,"C:/REMOVE"); CHECK(!(f.flags&1)); f=path_call(0x3a00,"C:/REMOVE"); CHECK(!(f.flags&1));
    f=path_call(0x4100,"C:/UNIQUE.DAT"); CHECK(!(f.flags&1));
    puts("H49-06 mutation: PASS transfers, EOF, resize, seeks, timestamp, dispositions, rename/cwd");
}
static void sharing_tests(void) {
    static const char *matrix[15]={
        "YYYNNN1NNNNN1NN","YYYNNNNNNNNNNNN","YYYNNNNNNNNNNNN",
        "CCCNNNNNNNNNNNN","CCCNNNNNNNNNNNN","CCCNNNNNNNNNNNN",
        "2CCNNNYNNNNNYNN","CCCNNNNNNYNNYNN","CCCNNNNNNNNNYNN",
        "CCCNNNNYNNNNNYN","CCCNNNNNNNYNNYN","CCCNNNNNNNNNNYN",
        "2CCNNNYYYNNNYYY","CCCNNNNNNYYYYYY","CCCNNNNNNNNNYYY"};
    static const unsigned access[]={VFS_READ,VFS_WRITE,VFS_READ|VFS_WRITE};
    for (unsigned same=0;same<2;same++) for (unsigned ro=0;ro<2;ro++)
    for (unsigned old=0;old<15;old++) for (unsigned next=0;next<15;next++) {
        char cell=matrix[old][next]; int expected=cell=='Y' ? 0 : cell=='C' ? -VFS_ECRITICAL_SHARE : -VFS_ESHARE;
        if (cell=='1') expected=ro ? 0 : -VFS_ESHARE;
        if (cell=='2') expected=ro ? 0 : -VFS_ECRITICAL_SHARE;
        if (old<3 && next<3 && !same) expected=ro && old==0 && next==0 ? 0 : -VFS_ECRITICAL_SHARE;
        CHECK(vfs_dos_share(old/3,access[old%3],1,next/3,access[next%3],same ? 1 : 2,ro)!=999);
        int actual=vfs_dos_share(old/3,access[old%3],1,next/3,access[next%3],same ? 1 : 2,ro);
        if (actual!=expected) { fprintf(stderr,"matrix old=%u next=%u ro=%u same=%u actual=%d expected=%d\n",old,next,ro,same,actual,expected); exit(1); }
    }
    unsigned h=create_file("C:/LOCK.DAT");
    struct dos_file_frame f=transfer_file(0x4000,h,64); CHECK(!(f.flags&1));
    f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=0; f.dx=16; f.si=0; f.di=32;
    f=call(f); CHECK(!(f.flags&1));
    /* A native VFS client sees the exact same node and mandatory lock. */
    int n=vfs_open(&native_table,"C:/LOCK.DAT",VFS_READ,VFS_DENY_NONE,0);
    CHECK(n<0); /* compatibility open denies a native client */
    f=frame(0x5c01); f.bx=(uint16_t)h; f.cx=0; f.dx=16; f.si=0; f.di=31; f=call(f); CHECK((f.flags&1) && f.ax==33);
    f=frame(0x5c01); f.bx=(uint16_t)h; f.cx=0; f.dx=16; f.si=0; f.di=32; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=65535; f.dx=65535; f.si=0; f.di=1; f=call(f); CHECK(f.flags&1);
    close_file(h);
    n=vfs_open(&native_table,"C:/LOCK.DAT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(n>=0);
    path_set("C:/LOCK.DAT"); f=frame(0x3d42); f.dx=0x100; f=call(f); CHECK(!(f.flags&1)); h=f.ax;
    struct vfs_description *nd=native_table.handles[n],*dd=table.handles[bridge.sft[bridge.process[0].handles[h]].handle]; CHECK(nd->node==dd->node);
    f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=0; f.dx=0; f.si=0; f.di=16; f=call(f); CHECK(!(f.flags&1));
    size_t done; uint8_t data[16]; CHECK(vfs_read(&native_table,n,data,16,&done)==-VFS_ELOCK);
    CHECK(vfs_truncate(&native_table,n,0)==-VFS_ELOCK);
    CHECK(vfs_open(&native_table,"C:/LOCK.DAT",VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0)==-VFS_ELOCK);
    f=frame(0x5c00); f.bx=(uint16_t)h; f.dx=16; f.cx=0; f.si=0; f.di=16; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x4500); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1)); unsigned duplicate=f.ax;
    close_file(duplicate); /* Any duplicate close clears this PSP's locks. */
    OK(vfs_read(&native_table,n,data,16,&done));
    for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) {
        f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=0; f.dx=(uint16_t)(1024+2*i); f.si=0; f.di=1; f=call(f); CHECK(!(f.flags&1));
    }
    f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=0; f.dx=8000; f.si=0; f.di=0; f=call(f); CHECK((f.flags&1) && f.ax==36);
    f=frame(0x5c01); f.bx=(uint16_t)h; f.cx=0; f.dx=1024; f.si=0; f.di=1; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x5c00); f.bx=(uint16_t)h; f.cx=0; f.dx=8000; f.si=0; f.di=0; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x5c01); f.bx=(uint16_t)h; f.cx=0; f.dx=8000; f.si=0; f.di=0; f=call(f); CHECK(!(f.flags&1));
    close_file(h); OK(vfs_read(&native_table,n,data,16,&done)); OK(vfs_close(&native_table,n));
    puts("H49-04 sharing: PASS 15x15 x owner x readonly; asymmetric critical cells; common-node locks");
}
static void search_tests(void) {
    for (unsigned i=0;i<300;i++) { char p[64]; snprintf(p,sizeof(p),"C:/DIR/F%03u.DAT",i); int h=vfs_open(&native_table,p,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0); OK(vfs_close(&native_table,h)); }
    struct dos_file_frame f=frame(0x1a00); f.ds=0x5000; f.dx=0x800; f=call(f); CHECK(!(f.flags&1));
    memset(guest+0x507ff,0x4a,45); path_set("C:/DIR/*.*"); f=frame(0x4e00); f.cx=0; f.dx=0x100; f=call(f); CHECK(!(f.flags&1));
    CHECK(guest[0x507ff]==0x4a && guest[0x5082b]==0x4a); unsigned count=1;
    while (!(f.flags&1)) { f=call(frame(0x4f00)); if (!(f.flags&1)) count++; }
    CHECK(f.ax==18 && count==302 && guest[0x507ff]==0x4a && guest[0x5082b]==0x4a);
    /* EOF retains authority for unobserved guest copies until PSP exit. */
    for (unsigned i=0;i<DOS_FILE_SEARCHES;i++)
        CHECK(i ? !bridge.cursor[i].used : bridge.cursor[i].used && bridge.cursor[i].psp==bridge.selected &&
            bridge.cursor[i].find.generation==space.generation[2]);
    path_set("C:/DIR/F00?.DAT"); f=frame(0x4e00); f.cx=0; f.dx=0x100; f=call(f); CHECK(!(f.flags&1));
    memcpy(guest+0x50900,guest+0x50800,43);
    f=frame(0x1a00); f.dx=0x900; f=call(f); CHECK(!(f.flags&1));
    f=call(frame(0x4f00)); CHECK(!(f.flags&1)); guest[0x50906]^=1;
    f=call(frame(0x4f00)); CHECK((f.flags&1) && f.ax==18);
    path_set("C:/DIR/ATTR"); f=frame(0x3900); f.dx=0x100; f=call(f); CHECK(!(f.flags&1));
    const char *special[]={"C:/DIR/HIDDEN.DAT","C:/DIR/SYSTEM.DAT"};
    for (unsigned i=0;i<2;i++) { unsigned h=create_file(special[i]); close_file(h); f=path_call(0x4301,special[i]);
        /* path_call uses CX=0; set the actual attributes with a separate call. */
        f=frame(0x4301); f.dx=0x100; f.cx=(uint16_t)(i ? FAT_ATTR_SYSTEM : FAT_ATTR_HIDDEN); f=call(f); CHECK(!(f.flags&1)); }
    for (unsigned i=0;i<2;i++) {
        path_set(special[i]); f=frame(0x4e00); f.dx=0x100; f.cx=0; f=call(f); CHECK((f.flags&1) && f.ax==18);
        f=frame(0x4e00); f.dx=0x100; f.cx=(uint16_t)(i ? FAT_ATTR_SYSTEM : FAT_ATTR_HIDDEN); f=call(f); CHECK(!(f.flags&1));
        CHECK(guest[0x50915]==(i ? FAT_ATTR_SYSTEM : FAT_ATTR_HIDDEN)); f=call(frame(0x4f00)); CHECK(f.flags&1);
    }
    path_set("C:/DIR/ATTR"); f=frame(0x4e00); f.dx=0x100; f.cx=0; f=call(f); CHECK((f.flags&1) && f.ax==18);
    f=frame(0x4e00); f.dx=0x100; f.cx=FAT_ATTR_DIR; f=call(f); CHECK(!(f.flags&1) && (guest[0x50915]&FAT_ATTR_DIR));
    f=call(frame(0x4f00)); CHECK(f.flags&1);
    path_set("C:/*.*"); f=frame(0x4e00); f.dx=0x100; f.cx=FAT_ATTR_VOLUME; f=call(f);
    CHECK(!(f.flags&1) && guest[0x50915]==FAT_ATTR_VOLUME && !strcmp((char *)guest+0x5091e,"CIUKIDOS"));
    f=call(frame(0x4f00)); CHECK((f.flags&1) && f.ax==18);
    f=path_call(0x4e00,"C:/MISSING/PATH/*.*"); CHECK((f.flags&1) && f.ax==3);
    OK(vfs_mkdir(&native_table,"C:/EMPTY",0)); f=path_call(0x4e00,"C:/EMPTY/*.*"); CHECK((f.flags&1) && f.ax==18);
    puts("H49-05 search: PASS 300 entries, masks, 43-byte guards, copied/tampered cursor");
}
static void device_tests(void) {
    struct dos_file_frame f=path_call(0x3d02,"C:/DIR/NUL.TXT"); CHECK(!(f.flags&1)); unsigned h=f.ax;
    f=frame(0x4400); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1) && f.dx==0x84);
    f=transfer_file(0x4000,h,9); CHECK(!(f.flags&1) && f.ax==9);
    f=transfer_file(0x3f00,h,9); CHECK(!(f.flags&1) && f.ax==0); close_file(h);
    f=path_call(0x3d40,"C:/EXTENDED.DAT"); CHECK(!(f.flags&1)); h=f.ax;
    f=frame(0x4600); f.bx=(uint16_t)h; f.cx=0; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x4400); f.bx=0; f=call(f); CHECK(!(f.flags&1) && f.dx==0x842);
    f=frame(0x4406); f.bx=0; f=call(f); CHECK(!(f.flags&1) && (f.ax&255)==0);
    f=frame(0x4402); f.bx=0; f=call(f); CHECK((f.flags&1) && f.ax==1);
    close_file(0); close_file(h);
    f=frame(0x4408); f.bx=3; f=call(f); CHECK(!(f.flags&1) && f.ax==1);
    for (unsigned drive=3;drive<=4;drive++) {
        f=frame(0x4409); f.bx=(uint16_t)drive; f=call(f); CHECK(!(f.flags&1) && !(f.dx&0x1000));
        f=frame(0x440e); f.bx=(uint16_t)drive; f=call(f); CHECK(!(f.flags&1) && !(f.ax&255));
        f=frame(0x3200); f.dx=(uint16_t)drive; f=call(f); CHECK(!(f.flags&1) && !(f.ax&255));
        const uint8_t *dp=guest+((uint32_t)f.ds<<4)+f.bx;
        CHECK(dp[0]==drive-1 && fs_rd16(dp+2)==512 && dp[4]==volume.spc-1 && dp[8]==volume.fats);
        CHECK(fs_rd16(dp+6)==volume.reserved && fs_rd16(dp+0xb)==volume.data_sector);
        CHECK(fs_rd16(dp+0xf)==volume.fat_sectors && dp[0x17]==0xf8);
        CHECK(fs_rd16(dp+0xd)==volume.clusters+1 && fs_rd16(dp+0x1f)==volume.free_clusters);
    }
    f=call(frame(0x1f00)); CHECK(!(f.flags&1) && !(f.ax&255) && guest[((uint32_t)f.ds<<4)+f.bx]==2);
    /* De-ICE selects C:, checks free space, builds its target from the
     * current drive plus AH=47h, then creates and enters the directory. */
    f=frame(0x0e00); f.dx=2; f=call(f); CHECK(!(f.flags&1));
    f=call(frame(0x1900)); CHECK((f.ax&255)==2);
    char destination[16]={(char)('A'+(f.ax&255)),':','\\',0};
    f=frame(0x3600); f.dx=3; f=call(f); CHECK(f.ax!=0xffff && f.bx<=f.dx && f.cx==512);
    f=frame(0x4700); f.dx=0; f.ds=0x6000; f.si=0x300; f=call(f); CHECK(!(f.flags&1));
    CHECK(!guest[0x60300]); /* the returned root CWD has no prefix */
    strcat(destination,"DOOMS"); CHECK(!strcmp(destination,"C:\\DOOMS"));
    f=path_call(0x3900,destination); CHECK(!(f.flags&1));
    f=path_call(0x3b00,destination); CHECK(!(f.flags&1));
    f=path_call(0x3b00,"C:/"); CHECK(!(f.flags&1));
    f=path_call(0x3a00,destination); CHECK(!(f.flags&1));
    f=path_call(0x3c00,"D:/DENIED.DAT"); CHECK((f.flags&1) && f.ax==5);
    f=frame(0x0e00); f.dx=3; f=call(f); CHECK(!(f.flags&1) && (f.ax&255)==4);
    f=call(frame(0x1900)); CHECK((f.ax&255)==3);
    f=frame(0x0e00); f.dx=2; f=call(f); CHECK(!(f.flags&1));
    f=call(frame(0x1b00)); CHECK(!(f.flags&1) && (f.ax&255)==1 && f.cx==512 && guest[((unsigned)f.ds<<4)+f.bx]==0xf8);
    f=frame(0x1c00); f.dx=3; f=call(f); CHECK(!(f.flags&1) && (f.ax&255)==1);
    f=frame(0x1c00); f.dx=26; f=call(f); CHECK(!(f.flags&1) && (f.ax&255)==255);
    f=frame(0x3600); f.dx=3; f=call(f); CHECK(!(f.flags&1) && f.ax==1 && f.cx==512 && f.bx<f.dx);
    f=frame(0x2f00); f=call(f); CHECK(f.es==0x5000 && f.bx==0x900);
    f=frame(0x440b); f.cx=7; f.dx=0; f=call(f); CHECK(!(f.flags&1) && bridge.retry_pause==7 && bridge.retry_count==3);
    f=frame(0x440b); f.cx=1; f.dx=3; f=call(f); CHECK(!(f.flags&1));
    f=frame(0x0d00); f=call(f); CHECK(!(f.flags&1));
    f=path_call(0x3d40,"C:/EXTENDED.DAT"); CHECK(!(f.flags&1)); h=f.ax;
    f=frame(0x6800); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1)); close_file(h);
    puts("H49-07 devices: PASS NUL, redirected handle zero, unsupported IOCTL, read-only view");
}
/* fx-bc-cp (RK 26.4 Table 26.3) keeps resolved paths and names in the VFS
 * lookup cache; a hit legitimately completes an open without device I/O.
 * Injected read failures below exercise the cold-lookup path, so they first
 * retire every cached row the way a raw rewrite or remount does. */
static void cold_lookup(void) { vfs_lock(&space,0); vfs_lookup_changed_locked(&space); vfs_unlock(&space); }
static void error_tests(bool continuation) {
    static const struct {int fs;unsigned code;} cases[]={
        {FS_EOPNOTSUPP,1},{FS_EINVAL,87},{FS_ENAMETOOLONG,87},{FS_EILSEQ,87},{FS_ELOOP,87},
        {FS_ENOENT,2},{FS_ENOTDIR,3},{FS_EMFILE,4},{FS_EBADF,6},{FS_ENOMEM,8},{FS_EXDEV,17},
        {FS_EROFS,19},{FS_EIO,30},{FS_EUCLEAN,30},{FS_EQUARANTINED,30},{FS_EAGAIN,21},{FS_ENXIO,21},
        {FS_EBUSY,32},{VFS_ESHARE,32},{VFS_ECRITICAL_SHARE,32},{VFS_ELOCK,33},{VFS_ELOCKFULL,36},
        {FS_ENOSPC,39},{FS_EFBIG,39},{FS_EEXIST,80},{FS_EACCES,5},{FS_EISDIR,5},{FS_ENOTEMPTY,5}};
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) { struct dos_file_error e; dos_file_error_from_fs(&e,-cases[i].fs,false); CHECK(e.code==cases[i].code && e.class_ && e.action && e.locus); }
    /* fx-emptydrive: an empty CD-ROM/floppy letter is "drive not ready" (15h,
     * media class 0Bh, retry after user intervention 07h, block device 02h). */
    { struct dos_file_error e; dos_file_error_from_fs(&e,-FS_ENXIO,false); CHECK(e.code==21 && e.class_==11 && e.action==7 && e.locus==2); }
    /* Warm lookup: an armed read failure is not reached and no INT 24h is raised. */
    path_set("C:/EXTENDED.DAT"); struct dos_file_frame f=frame(0x3d40); f.dx=0x100;
    unsigned warm_reads=reads, warm_hits=space.name_cache_hits+space.path_cache_hits, warm_callbacks=callbacks;
    fail_read=1; CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_DONE && !(f.flags&1));
    CHECK(fail_read==1 && reads==warm_reads && callbacks==warm_callbacks && space.name_cache_hits+space.path_cache_hits>warm_hits);
    fail_read=0; close_file(f.ax);
    path_set("C:/EXTENDED.DAT"); f=frame(0x3d40); f.dx=0x100; cold_lookup();
    fail_read=1; CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING); CHECK(callbacks && callback_token);
    CHECK(bridge.callback.cs==0x7000 && bridge.callback.ip==0x1234 && bridge.callback.sp==0x7fe2);
    CHECK(fs_rd16(guest+0x67fe2)==0x1050 && fs_rd16(guest+0x67fe4)==0xf000);
    CHECK(fs_rd16(guest+0x67fe8)==0x3d40 && fs_rd16(guest+0x67ffe)==0x0ed4);
    struct dos_file_frame query=frame(0x5900); query.bx=0; query=call(query); CHECK(query.ax==30);
    query=frame(0x3c00); query=call(query); CHECK(query.ax==5 && (query.flags&1) && bridge.critical);
    CHECK(guest[0x80000]==1 && guest[0x80001]==0 && guest[0x83000]==0);
    CHECK(dos_file_complete(&bridge,callback_token,1,&f)==DOS_FILE_DONE); CHECK(!(f.flags&1)); close_file(f.ax);
    path_set("C:/EXTENDED.DAT"); f=frame(0x3d40); f.dx=0x100; cold_lookup(); fail_read=1;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING);
    CHECK(dos_file_complete(&bridge,callback_token,3,&f)==DOS_FILE_DONE && f.ax==83 && (f.flags&1));
    query=frame(0x5900); query.bx=0; query=call(query); CHECK(query.ax==30);
    /* A nonreturning handler consumes the original budget and yields a
     * completion without invoking a second callback or extending its time. */
    path_set("C:/EXTENDED.DAT"); f=frame(0x3d40); f.dx=0x100; cold_lookup(); fail_read=1;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING);
    wall_time=bridge.deadline; CHECK(dos_file_poll(&bridge,&f) && f.ax==83 && !bridge.critical);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_COMMIT,0x3000,0,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PSP_SELECT,0x2000,0,expanded(0x2000)));
    path_set("C:/EXTENDED.DAT"); f=frame(0x3d40); f.dx=0x100; cold_lookup(); fail_read=1;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING);
    CHECK(dos_file_complete(&bridge,callback_token,2,&f)==DOS_FILE_PENDING && aborts==1);
    CHECK(bridge.process[0].used && !bridge.process[1].used && bridge.owning==0x2000 && bridge.selected==0x2000);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PROCESS_EXIT,0x3000,0,expanded(0x3000)));
    f=path_call(0x3d40,"C:/CAPACITY.DAT"); CHECK(!(f.flags&1)); unsigned handle=f.ax;
    memset(guest+0x50400,0xcc,16); stop_on_read=true;
    f=frame(0x3f00); f.bx=(uint16_t)handle; f.cx=16; f.dx=0x400;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING);
    for (unsigned i=0;i<16;i++) CHECK(guest[0x50400+i]==0xcc);
    CHECK(!space.active && !space.reserved && !pins);
    cancel_request=false; close_file(handle);
    if (continuation) CHECK(!bridge.cleanup_status);
    puts("H49-08 errors/critical: PASS mapping, nested 59h, one-shot retry, fail/cause preservation");
}
static bool request_cancel(void *arg) { (void)arg; return cancel_request; }
static void wait_tests(void) {
    struct vfs_wait_info evidence={0};
    struct vfs_request r={.deadline=wall_time+2000000,.now=wall,.cancelled=request_cancel,
        .pause=pause_time,.owner=0x49,.wait=&evidence};
    fs_lock_take(&space.lock); uint64_t begin=wall_time;
    CHECK(vfs_admit(&space,1u<<2,&r)==-VFS_ETIMEOUT); CHECK(wall_time-begin==2000000);
    CHECK(evidence.valid && evidence.owner==0x49 && evidence.elapsed_us==2000000 && evidence.reason==VFS_WAIT_NAMESPACE && evidence.outcome==-VFS_ETIMEOUT);
    fs_lock_drop(&space.lock);
    memset(&evidence,0,sizeof(evidence)); r.deadline=wall_time+2000000; cancel_request=true;
    CHECK(vfs_admit(&space,1u<<2,&r)==-VFS_ECANCELLED); cancel_request=false;
    memset(&evidence,0,sizeof(evidence)); r.deadline=wall_time+2000000; OK(vfs_admit(&space,1u<<2,&r)); vfs_unlock(&space);
    CHECK(space.next[2]==space.serving[2] && !space.waiters);
    /* The predecessor owns a real production volume reservation during I/O. */
    vfs_lock(&space,1u<<2); struct vfs_io_state io=vfs_io_begin_locked(&space);
    memset(&evidence,0,sizeof(evidence)); r.deadline=wall_time+2000000; begin=wall_time;
    CHECK(vfs_admit(&space,1u<<2,&r)==-VFS_ETIMEOUT && wall_time-begin==2000000);
    CHECK(evidence.reason==VFS_WAIT_VOLUME && evidence.elapsed_us==2000000 && evidence.drives==(1u<<2));
    vfs_io_end_locked(&space,io); vfs_unlock(&space);
    memset(&evidence,0,sizeof(evidence)); r.deadline=wall_time+2000000; OK(vfs_admit(&space,1u<<2,&r)); vfs_unlock(&space);
    CHECK(space.next[2]==space.serving[2] && !space.waiters);
    puts("H49-08 admission: PASS exact fake deadline, cancellation, successor and no ticket holes");
}
static void trace_tests(void) {
    struct dos_file_wait wait_record; while (dos_file_wait_pop(&bridge,&wait_record)) { }
    unsigned dropped_before=bridge.dropped;
    bridge.trace_enabled=true; struct dos_file_frame f=frame(0x1900); f=call(f);
    struct dos_file_trace enter,ret; CHECK(dos_file_trace_pop(&bridge,&enter)); CHECK(dos_file_trace_pop(&bridge,&ret));
    CHECK(!enter.returning && ret.returning && enter.sequence==ret.sequence && ret.frame.ax==0x1902);
    f=frame(0x3000); CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_CHAIN);
    wall_time+=500; monitor_time+=10; f.ax=0x0500; dos_file_observe_return(&bridge,&f);
    CHECK(dos_file_trace_pop(&bridge,&enter) && dos_file_trace_pop(&bridge,&ret));
    CHECK(ret.returning && ret.wall_us==500 && ret.monitor_us==10 && ret.sequence==enter.sequence);
    f=frame(0x1900);
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_DPMI_0300,0x21)==DOS_FILE_DONE);
    CHECK(bridge.trace_count==1); wall_time+=77; monitor_time+=3;
    dos_file_observe_return(&bridge,&f);
    CHECK(dos_file_trace_pop(&bridge,&enter) && dos_file_trace_pop(&bridge,&ret));
    CHECK(ret.returning && ret.wall_us==77 && ret.monitor_us==3 && ret.sequence==enter.sequence);
    for (unsigned i=0;i<100;i++) (void)call(frame(0x1900));
    CHECK(bridge.trace_count==DOS_FILE_TRACE && bridge.dropped==dropped_before+72);
    while (dos_file_trace_pop(&bridge,&ret)) { }
    printf("group=dos_api vm=%u gen=%u seq=%" PRIu64 " phase=return psp=%04x origin=%u vector=21 ax=%04x bx=%04x cx=%04x dx=%04x ds=%04x es=%04x si=%04x di=%04x cf=%u bytes=%u monitor_us=%" PRIu64 " wall_us=%" PRIu64 " dropped=%u\n",
        bridge.id,ret.generation,ret.sequence,ret.psp,ret.origin,ret.frame.ax,ret.frame.bx,ret.frame.cx,ret.frame.dx,ret.frame.ds,ret.frame.es,ret.frame.si,ret.frame.di,ret.frame.flags&1,ret.bytes,ret.monitor_us,ret.wall_us,bridge.dropped);
    puts("H49-09 trace: PASS paired/chained return, monitor/wall distinction, bounded drop accounting");
}
static void provider_tests(void) {
    static struct dos_file_volume private;
    struct cache_stats before,after;
    OK(cache_init(&cache,65536)); cache_stats(&cache,&before);
    OK(dos_file_volume_open(&private,&cache,&device,true));
    CHECK(device.fat_window && device.fat_window==private.fat_window); /* fx-fatwindow: the mount owns it */
    int h=vfs_open(&private.table,"C:/PROVIDER.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    uint8_t bytes[512]; memset(bytes,0x37,sizeof(bytes)); size_t n; uint64_t position;
    OK(vfs_write(&private.table,h,bytes,sizeof(bytes),&n)); CHECK(n==512);
    struct fat_entry entry; OK(vfs_handle_stat(&private.table,h,&entry,0));
    uint32_t sector=private.fat.data_sector+(entry.first-2)*private.fat.spc;
    bytes[0]=0x48; OK(dos_file_volume_raw(&private,sector,bytes,true,0));
    for (unsigned i=0;i<10000;i++) {
        OK(vfs_seek(&private.table,h,0,VFS_SEEK_SET,&position));
        OK(vfs_read(&private.table,h,bytes,512,&n)); CHECK(n==512 && bytes[0]==0x48 && bytes[511]==0x37);
    }
    /* Raw and file writes share one mount/provider and observe each other. */
    OK(vfs_seek(&private.table,h,0,VFS_SEEK_SET,&position)); bytes[1]=0x59;
    OK(vfs_write(&private.table,h,bytes,512,&n));
    OK(dos_file_volume_raw(&private,sector,bytes,false,0)); CHECK(bytes[1]==0x59);
    int moved=vfs_open(&private.table,"C:/RELOCATE.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(moved>=0);
    memset(bytes,0xa1,sizeof(bytes)); OK(vfs_write(&private.table,moved,bytes,sizeof(bytes),&n));
    struct fat_entry relocation; OK(vfs_handle_stat(&private.table,moved,&relocation,0)); OK(vfs_close(&private.table,moved));
    uint32_t owning=private.fat.root_sector+entry.index/16,other=private.fat.root_sector+relocation.index/16;
    OK(dos_file_volume_raw(&private,owning,bytes,false,0)); fs_wr16(bytes+(entry.index%16)*32+26,(uint16_t)relocation.first);
    if (owning==other) fs_wr16(bytes+(relocation.index%16)*32+26,(uint16_t)entry.first);
    OK(dos_file_volume_raw(&private,owning,bytes,true,0));
    if (owning!=other) { OK(dos_file_volume_raw(&private,other,bytes,false,0)); fs_wr16(bytes+(relocation.index%16)*32+26,(uint16_t)entry.first); OK(dos_file_volume_raw(&private,other,bytes,true,0)); }
    OK(vfs_seek(&private.table,h,0,VFS_SEEK_SET,&position)); OK(vfs_read(&private.table,h,bytes,512,&n)); CHECK(n==512 && bytes[0]==0xa1);
    OK(dos_file_volume_raw(&private,owning,bytes,false,0)); bytes[(entry.index%16)*32]='X';
    uint32_t generation=private.space.generation[2]; OK(dos_file_volume_raw(&private,owning,bytes,true,0));
    CHECK(private.space.generation[2]!=generation && vfs_read(&private.table,h,bytes,1,&n)==-FS_EIO);
    OK(vfs_close(&private.table,h)); OK(dos_file_volume_close(&private)); CHECK(!device.fat_window);
    cache_stats(&cache,&after);
    CHECK(before.data_pages==after.data_pages && before.meta_pages==after.meta_pages && before.dirty_bytes==after.dirty_bytes);
    for (unsigned i=0;i<CACHE_DEVICES;i++) CHECK(!cache.devices[i].dev);
    printf("H49 ledger cache_data_pages=%u->%u cache_meta_pages=%u->%u dirty_bytes=%u->%u\n",
        before.data_pages,after.data_pages,before.meta_pages,after.meta_pages,before.dirty_bytes,after.dirty_bytes);
    cache_destroy(&cache); CHECK(!fs_host_contig_live);
    puts("H49-03 provider: PASS one native FAT mount, raw/file interleave, 10000 reads, no duplicate cache pages");
}
static struct d48_media d48_test_media;
static int d48_test_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *buffer) {
    int e=blkdev_range(dev,lba,count);
    for (unsigned i=0;!e && i<count;i++) e=d48_sector(dev->ctx,D48_E_START+(unsigned)lba+i,(uint8_t *)buffer+i*512,false);
    return e;
}
static void d48_fixture_tests(void) {
    for (unsigned reply=1;reply<=3;reply++) {
        setup(); static struct dos_file_volume removable;
        d48_reset(&d48_test_media,reply==1 ? 1 : 2,++fixture_generation);
        struct blkdev dev={.read=d48_test_read,.capacity=D48_VOLUME_SECTORS,.sector_size=512,
            .media_generation=fixture_generation,.logical=true,.ctx=&d48_test_media};
        OK(dos_file_volume_open(&removable,&cache,&dev,false));
        OK(dos_file_map(&bridge,4,&removable.table,2,true));
        struct dos_file_frame opened=path_call(0x3d00,"E:/D48FAULT.DAT");
        CHECK(!(opened.flags&1) && !d48_test_media.failures);
        unsigned handle=opened.ax;
        struct dos_file_frame entry=frame(0x3d00);
        d48_open_enter(&d48_test_media,&entry,true);
        struct dos_file_frame returned=entry;returned.ax=(uint16_t)handle;returned.flags&=~1u;
        d48_open_return(&d48_test_media,&returned,false);
        CHECK(d48_test_media.armed && d48_test_media.opens==1);
        struct dos_file_frame f=frame(0x3f00);f.bx=(uint16_t)handle;f.cx=4096;f.dx=0x400;
        bridge.trace_enabled=true;
        unsigned before=callbacks;
        CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING);
        CHECK(callbacks==before+1 && d48_test_media.failures==1);
        CHECK(dos_file_complete(&bridge,callback_token,reply,&f)==(reply==2 ? DOS_FILE_PENDING : DOS_FILE_DONE));
        struct dos_file_trace enter,returned_trace;
        CHECK(dos_file_trace_pop(&bridge,&enter) && dos_file_trace_pop(&bridge,&returned_trace));
        CHECK(!enter.returning && !enter.terminated && enter.sequence==returned_trace.sequence);
        CHECK(reply==2 ? returned_trace.terminated==1 && !returned_trace.returning : returned_trace.returning && !returned_trace.terminated);
        if (reply==1) { CHECK(!(f.flags&1) && f.ax==4096);for (unsigned i=0;i<4096;i++) CHECK(guest[0x50400+i]=='F');close_file(handle); }
        if (reply==3) {
            CHECK((f.flags&1) && f.ax==83);
            struct dos_file_frame error=frame(0x5900);error.bx=0;error=call(error);CHECK(error.ax==30);
            close_file(handle);
        }
        if (reply==2) CHECK(bridge.aborted_psp==0x2000);
        CHECK(d48_test_media.failures==1);
        dos_file_cancel(&bridge);bridge.view[4]=(struct dos_file_view){0};
        OK(dos_file_volume_close(&removable));teardown();
        d48_reset(&d48_test_media,1,++fixture_generation);
        CHECK(!d48_test_media.armed && !d48_test_media.failures && !d48_test_media.opens);
    }
    puts("H51 critical fixture: PASS real FAT/VFS provider open/read, one-shot Retry, persistent Fail/Abort, fresh generation and teardown");
}
static bool alias_reverse;
static unsigned alias_enumerations;
static uint32_t alias_generation(struct fs_ro_volume *v) { (void)v; return 1; }
static void alias_unmount(struct fs_ro_volume *v) { (void)v; }
static int alias_readdir(struct fs_ro_volume *v,uint64_t directory,struct fs_ro_cursor *cursor,struct fs_ro_node *out) {
    (void)v; CHECK(directory==1); unsigned index=(unsigned)cursor->opaque[0]; alias_enumerations++;
    if (index==302) return -FS_ENOENT;
    cursor->opaque[0]++; if (alias_reverse) index=301-index;
    memset(out,0,sizeof(*out)); out->id=index+2; out->parent=1; out->attr=1;
    if (!index) strcpy(out->name,"COLLIS~1.TXT");
    else if (index==1) { strcpy(out->name,"Preserved supplied alias.bin"); strcpy(out->alias,"KEEP~9.BIN"); }
    else snprintf(out->name,sizeof(out->name),"Collision long name %03u.txt",index-2);
    return 0;
}
static const struct fs_ro_ops alias_ops={.unmount=alias_unmount,.readdir=alias_readdir,.generation=alias_generation};
static void alias_tests(void) {
    OK(cache_init(&cache,65536));
    for (unsigned reverse=0;reverse<2;reverse++) {
        alias_reverse=reverse; struct fs_ro_volume ro={.ops=&alias_ops,.cache=&cache,.dev=&device,.mounted=true,.mount_generation=1};
        struct fs_ro_node node;
        OK(fs_ro_lookup(&ro,1,"COLLIS~2.TXT",&node)); CHECK(!strcmp(node.name,"Collision long name 000.txt"));
        OK(fs_ro_lookup(&ro,1,"COLLIS~1.TXT",&node)); CHECK(!strcmp(node.name,"COLLIS~1.TXT"));
        OK(fs_ro_lookup(&ro,1,"KEEP~9.BIN",&node)); CHECK(!strcmp(node.alias,"KEEP~9.BIN"));
        unsigned calls=alias_enumerations; uint32_t cursor=0,count=0;
        while (!fs_ro_next(&ro,1,&cursor,&node)) count++;
        CHECK(count==302 && alias_enumerations==calls && ro.view_count==1);
        for (unsigned i=0;i<300;i++) {
            char name[64]; snprintf(name,sizeof(name),"Collision long name %03u.txt",i);
            OK(fs_ro_lookup(&ro,1,name,&node)); CHECK(node.id==i+4 && node.alias[0]);
        }
        fs_ro_unmount(&ro); CHECK(!ro.views && !ro.view_count);
    }
    cache_destroy(&cache);
    puts("H49-05 aliases: PASS 302 read-only names, reserved/supplied aliases, reversed source order, one map per generation");
}
static void failure_and_cycle_tests(void) {
    unsigned injected=0;
    for (unsigned nth=1;nth<256;nth++) {
        format(); memset(&cache,0,sizeof(cache)); static struct dos_file_volume private;
        allocation_calls=0; allocation_fail=nth;
        int e=cache_init(&cache,65536);
        if (!e) {
            e=dos_file_volume_open(&private,&cache,&device,true);
            if (!e) OK(dos_file_volume_close(&private));
            CHECK(!device.fat_window); /* fx-fatwindow: a failed open detaches too */
            cache_destroy(&cache);
        }
        unsigned calls=allocation_calls; allocation_fail=0;
        CHECK(allocations_live==resident_allocations && !fs_host_contig_live);
        if (calls<nth) break;
        injected++;
    }
    CHECK(injected>10);
    for (unsigned cycle=0;cycle<100;cycle++) {
        setup(); unsigned h=create_file("C:/CYCLE.DAT");
        struct dos_file_frame f=transfer_file(0x4000,h,16); CHECK(!(f.flags&1));
        OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
        OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_COMMIT,0x3000,0,expanded(0x3000)));
        f=seek_file(h,0,0); CHECK(!(f.flags&1));
        OK(dos_file_lifecycle(&bridge,DOS_FILE_PROCESS_EXIT,0x3000,0,expanded(0x3000)));
        close_file(h);
        struct dos_file_frame before=frame(0x3d40),after=before;
        teardown();
        CHECK(dos_file_complete(&bridge,((uint64_t)cycle<<32)|bridge.generation,1,&after)==DOS_FILE_PENDING);
        CHECK(!memcmp(&before,&after,sizeof(before)) && allocations_live==resident_allocations);
    }
    printf("H49-09 lifetime: PASS cycles=100 allocation_failures=%u live_allocations=%u stale_completion=no_guest_write\n",injected,allocations_live);
}
#include "dos_file_h50_test.inc"
#include "dos_file_continuation_test.inc"
#include "dos_file_merge_test.inc"
#include "dos_drive_control_test.inc"
static int query_mount(void *arg,struct dfv2_ifs *s) {
    (void)arg;
    int e=dfv2_ifs_map(s,2,&table,2,false);
    return e ? e : dfv2_ifs_map(s,3,&table,2,true);
}
/* fx-dosvm-beta1: each native chunk costs three seconds of wall time (a
 * loaded host, a long FAT chain walk), more than the old 2 s query budget. */
static void slow_native_read(struct vfs_table *t,size_t n,bool after) {
    (void)n;
    if (after) return;
    CHECK(t->request && t->request->deadline==UINT64_MAX && !t->request->deadline_at && !t->request->hard_deadline);
    wall_time+=3000000;
}
static void cancel_completed_read(struct vfs_table *t,size_t done) {
    (void)t;
    if (done) { cancel_request=true; native_read_completed=0; }
}
/* Archive-independent caller buffers: the installer uses FC98:1000h for a
 * short read; larger transfers also cross between the IFS's 4 KiB chunks. */
static void unified_buffer_tests(struct dfv2_backend *back) {
    uint8_t *sft=guest+0x95000,*dta=guest+0x92000+DFV2_SDA_DTA;
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\BUFFER.BIN");
    memset(sft,0,59); fs_wr16(sft,1); fs_wr16(sft+2,2); fs_wr16(sft+0x31,0x2000);
    struct dfv2_call k={.ax=0x1117,.es=0x9500}; struct dfv2_critical crit={0};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    uint8_t expected[9000];
    for (unsigned i=0;i<sizeof(expected);i++) expected[i]=(uint8_t)(i*37u+11u);
    memcpy(guest+0x5fc98,expected,sizeof(expected));
    fs_wr16(dta,0xfc98); fs_wr16(dta+2,0x5000);
    k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=sizeof(expected)};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==sizeof(expected));
    CHECK(fs_rd32(sft+0x15)==sizeof(expected) && fs_rd32(sft+0x11)==sizeof(expected));
    fs_wr32(sft+0x15,0);
    memset(guest+0x6fc98,0xcc,sizeof(expected)+16); memset(guest+0x60000,0xa5,16);
    fs_wr16(dta+2,0x6000);
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=sizeof(expected)};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==sizeof(expected));
    CHECK(!memcmp(guest+0x6fc98,expected,sizeof(expected)));
    for (unsigned i=0;i<16;i++) CHECK(guest[0x60000+i]==0xa5 && guest[0x6fc98+sizeof(expected)+i]==0xcc);
    /* The exact failing short-read pattern, followed by EOF and a rejected
     * range. Reject before moving the SFT/native position or touching data. */
    fs_wr32(sft+0x15,1267); k=(struct dfv2_call){.ax=0x1109,.es=0x9500};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    fs_wr32(sft+0x15,0); memset(guest+0x6fc98,0xcc,4096);
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=4096};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==1267);
    CHECK(!memcmp(guest+0x6fc98,expected,1267) && guest[0x6fc98+1267]==0xcc);
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=4096};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !k.cx);
    for (unsigned writing=0;writing<2;writing++) {
        fs_wr16(dta,0xfff0); fs_wr16(dta+2,0xffff);
        k=(struct dfv2_call){.ax=writing ? 0x1109 : 0x1108,.es=0x9500,.cx=64};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==87);
        CHECK(fs_rd32(sft+0x15)==1267 && fs_rd32(sft+0x11)==1267);
    }
    /* Last legal byte is inclusive: FFFF:FFF0 + 16 ends at 10FFEF.
     * One extra byte must not call VFS or change any guest data or SFT. */
    for (unsigned writing=0;writing<2;writing++) {
        fs_wr16(dta,0xfff0); fs_wr16(dta+2,0xffff);
        fs_wr32(sft+0x15,0); memset(guest+0x10ffe0,0x6d,17);
        k=(struct dfv2_call){.ax=writing ? 0x1109 : 0x1108,.es=0x9500,.cx=16};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==16);
        CHECK(fs_rd32(sft+0x15)==16 && fs_rd32(sft+0x11)==1267);
        if (!writing) CHECK(!memcmp(guest+0x10ffe0,expected,16));
        uint8_t saved[17]; memcpy(saved,guest+0x10ffe0,sizeof(saved));
        unsigned before_reads=native_read_calls,before_writes=native_write_calls;
        struct dfv2_ifs *ifs=back->arg; struct fat_entry before_ent,after_ent;
        uint64_t before_position,after_position;
        OK(vfs_handle_stat(ifs->file[0].table,ifs->file[0].handle,&before_ent,&before_position));
        k=(struct dfv2_call){.ax=writing ? 0x1109 : 0x1108,.es=0x9500,.cx=17};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==87);
        CHECK(fs_rd32(sft+0x15)==16 && fs_rd32(sft+0x11)==1267);
        CHECK(native_read_calls==before_reads && native_write_calls==before_writes && !memcmp(saved,guest+0x10ffe0,sizeof(saved)));
        OK(vfs_handle_stat(ifs->file[0].table,ifs->file[0].handle,&after_ent,&after_position));
        CHECK(before_position==16 && after_position==before_position && after_ent.size==before_ent.size);
    }
    /* File writes read guest ROM + HMA (or low aliases). File reads into
     * this crossing range are forbidden because the prefix is ROM. */
    uint8_t low[16]; memcpy(low,guest,sizeof(low));
    memset(guest+0xffff0,0x31,16); memset(guest+0x100000,0x72,16); memset(guest,0xb4,16);
    for (unsigned enabled=0;enabled<2;enabled++) {
        bridge.a20=enabled; fs_wr16(dta,0); fs_wr16(dta+2,0xffff); fs_wr32(sft+0x15,0);
        k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=32};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==32);
        fs_wr16(dta+2,0x6000); fs_wr32(sft+0x15,0);
        k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=32};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==32);
        for (unsigned i=0;i<32;i++) CHECK(guest[0x60000+i]==(i<16 ? 0x31 : enabled ? 0x72 : 0xb4));
    }
    bridge.a20=true; memcpy(guest,low,sizeof(low));
    /* Fault before any bytes and after exactly one real 4096-byte chunk.
     * The guest/native positions, size, prefix and untouched tail agree. */
    fs_wr16(dta,0xfc98); fs_wr16(dta+2,0x5000);
    for (unsigned writing=0;writing<2;writing++) for (unsigned nth=1;nth<=2;nth++) {
        fs_wr32(sft+0x15,0);
        k=(struct dfv2_call){.ax=0x1109,.es=0x9500};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
        memcpy(guest+0x5fc98,expected,sizeof(expected));
        k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=writing ? 0 : sizeof(expected)};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
        fs_wr32(sft+0x15,0);
        if (!writing) memset(guest+0x5fc98,0xcc,sizeof(expected));
        unsigned before=native_faults;
        if (writing) native_write_fail=nth; else native_read_fail=nth;
        k=(struct dfv2_call){.ax=writing ? 0x1109 : 0x1108,.es=0x9500,.cx=sizeof(expected)};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !crit.raise);
        CHECK(native_faults==before+1 && !native_write_fail && !native_read_fail);
        unsigned done=nth==1 ? 0 : 4096;
        CHECK(nth==1 ? (k.flags&1) && k.ax==(writing ? 39 : 5) : !(k.flags&1) && k.cx==done);
        CHECK(fs_rd32(sft+0x15)==done && fs_rd32(sft+0x11)==(writing ? done : sizeof(expected)));
        struct fat_entry ent; uint64_t position;
        struct dfv2_ifs *ifs=back->arg;
        OK(vfs_handle_stat(ifs->file[0].table,ifs->file[0].handle,&ent,&position));
        CHECK(position==done && ent.size==(writing ? done : sizeof(expected)));
        if (!writing) {
            CHECK(!memcmp(guest+0x5fc98,expected,done));
            for (unsigned i=done;i<sizeof(expected);i++) CHECK(guest[0x5fc98+i]==0xcc);
        } else if (done) {
            fs_wr32(sft+0x15,0); memset(guest+0x5fc98,0xcc,sizeof(expected));
            k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=sizeof(expected)};
            CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==done);
            CHECK(!memcmp(guest+0x5fc98,expected,done) && guest[0x5fc98+done]==0xcc);
        }
    }
    puts("fx-d2adv2 IFS: PASS exact bound, one-byte overflow, A20 aliases, first/second native read/write faults");
    /* fx-dosvm-beta1: a DOS read waits for completion like a native read.
     * Before, the 2 s query budget turned a slow read into a short count
     * (the prefix) or, with no progress, a "Read fault" INT 24h (SW.GRP,
     * run f6cf25f5). Every chunk now takes 3 s; all bytes still arrive. */
    struct dfv2_ifs *slow_ifs=back->arg;
    fs_wr32(sft+0x15,0); memcpy(guest+0x5fc98,expected,sizeof(expected));
    k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=sizeof(expected)};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==sizeof(expected));
    for (unsigned amount=12;amount<=8192;amount=8192) {
        fs_wr32(sft+0x15,0); memset(guest+0x5fc98,0xcc,sizeof(expected));
        uint64_t before=wall_time; unsigned slow=slow_ifs->stats.slow,critical=slow_ifs->stats.critical;
        native_read_observe=slow_native_read;
        k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=amount};
        CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !crit.raise);
        native_read_observe=0;
        unsigned chunks=(amount+4095)/4096;
        CHECK(k.cx==amount && fs_rd32(sft+0x15)==amount && !memcmp(guest+0x5fc98,expected,amount));
        CHECK(wall_time-before>=3000000ull*chunks && slow_ifs->stats.slow==slow+1 && slow_ifs->stats.critical==critical);
        for (unsigned i=amount;i<sizeof(expected);i++) CHECK(guest[0x5fc98+i]==0xcc);
        if (amount==8192) break;
    }
    puts("fx-dosvm-beta1 IFS: PASS 3 s per native chunk, no read budget: full 12/8192-byte reads, no short count, no INT 24h");
    fs_wr32(sft+0x15,0); memset(guest+0x5fc98,0xcc,sizeof(expected));
    native_read_completed=cancel_completed_read;
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=12};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1));
    CHECK(fs_rd32(sft+0x15)==0);
    for (unsigned i=0;i<sizeof(expected);i++) CHECK(guest[0x5fc98+i]==0xcc);
    cancel_request=false;
    puts("fx-quakepak IFS: PASS cancellation after native completion leaves guest bytes and SFT unchanged");
    k=(struct dfv2_call){.ax=0x1106,.es=0x9500};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    puts("fx-d2adv IFS buffers: PASS linear reads/writes, multiple chunks, short read, EOF, invalid ranges");
}
#include "dos_file_lfn_test.inc"
/* fx-bc-dospipe (AX-17): COMMAND.COM's "PROG <C:\CIUKI$\IN >C:\CIUKI$\OUT"
 * opens the VM owner's pipe ends through the redirector. The fake pipe hands
 * out at most 700 bytes per read and accepts at most 1000 per write, as a
 * 4 KiB kernel pipe does while its peer drains it. */
static struct { uint8_t in[12000],out[12000]; size_t in_length,in_at,out_length; bool reader_gone; unsigned calls,cancelled; } pipe_fake;
static int fake_stdio_rw(void *arg,unsigned which,void *buffer,uint32_t n,bool write,bool (*stop)(void *),void *stop_arg) {
    CHECK(arg==&pipe_fake && n && n<=4096); pipe_fake.calls++;
    if (stop(stop_arg)) { pipe_fake.cancelled++; return -VFS_ECANCELLED; }
    if (write) {
        CHECK(which==DFV2_STDIO_OUT);
        if (pipe_fake.reader_gone) return 0;
        size_t take=n<1000 ? n : 1000; if (take>sizeof(pipe_fake.out)-pipe_fake.out_length) take=sizeof(pipe_fake.out)-pipe_fake.out_length;
        memcpy(pipe_fake.out+pipe_fake.out_length,buffer,take); pipe_fake.out_length+=take; return (int)take;
    }
    CHECK(which==DFV2_STDIO_IN);
    size_t take=pipe_fake.in_length-pipe_fake.in_at; if (take>n) take=n; if (take>700) take=700;
    memcpy(buffer,pipe_fake.in+pipe_fake.in_at,take); pipe_fake.in_at+=take; return (int)take;
}
static struct dfv2_call pipe_call(uint16_t ax,uint16_t cx) { return (struct dfv2_call){.ax=ax,.es=0x9500,.cx=cx}; }
static void unified_pipe_tests(struct dfv2_backend *back,struct dfv2_ifs *ifs) {
    uint8_t *sft=guest+0x95000,*dta=guest+0x92000+DFV2_SDA_DTA,*fn1=guest+0x92000+DFV2_SDA_FN1;
    struct dfv2_critical crit={0}; struct dfv2_call k; memset(&pipe_fake,0,sizeof(pipe_fake));
    uint64_t bytes_before=ifs->stats.pipe_bytes;
    /* Unbound (a VM created without CIUKI_DOSVM_BOOT_STDIO): an ordinary,
     * missing path; nothing reaches the pipe. */
    ifs->stdio=(struct dfv2_ifs_stdio){fake_stdio_rw,&pipe_fake,0};
    strcpy((char *)fn1,"C:\\CIUKI$\\IN"); memset(sft,0,59); fs_wr16(sft,1); fs_wr16(sft+0x31,0x2000);
    k=pipe_call(0x1116,0); k.arg=0;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==3 && !pipe_fake.calls);
    ifs->stdio.bound=(1u<<DFV2_STDIO_IN)|(1u<<DFV2_STDIO_OUT);
    /* IN: read-only open; a read fills the whole count across 700-byte
     * deliveries (COMMAND.COM's temporary-file semantics), then a short read
     * and a zero read mark the end of the input. */
    for (unsigned i=0;i<9000;i++) pipe_fake.in[i]=(uint8_t)(i*13u+7u);
    pipe_fake.in_length=9000;
    k=pipe_call(0x1116,0); k.arg=0x40; strcpy((char *)fn1,"C:\\CIUKI$\\IN");
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !crit.raise);
    CHECK(ifs->file[0].used && ifs->file[0].pipe==DFV2_STDIO_IN+1 && ifs->file[0].handle<0 && !ifs->file[0].table);
    CHECK(fs_rd16(sft+5)==(0x8000u|0x0040u|2u) && !memcmp(sft+0x20,"IN         ",11) && fs_rd32(sft+0x11)==0);
    CHECK(fs_rd32(sft+0x1b)==ifs->file[0].nonce && ifs->stats.pipe_opens==1);
    fs_wr16(dta,0x0100); fs_wr16(dta+2,0x6000); memset(guest+0x60100,0xcc,9100);
    k=pipe_call(0x1108,8192);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==8192);
    CHECK(!memcmp(guest+0x60100,pipe_fake.in,8192) && fs_rd32(sft+0x15)==8192 && pipe_fake.calls>=12);
    k=pipe_call(0x1108,4096); fs_wr16(dta,0x2100);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==808);
    CHECK(!memcmp(guest+0x62100,pipe_fake.in+8192,808) && guest[0x62100+808]==0xcc);
    k=pipe_call(0x1108,16);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !k.cx);
    /* No write through IN, no lock, no handle times; seek from the end is
     * the offset (length 0). A stop while waiting moves nothing. */
    k=pipe_call(0x1109,4);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !crit.raise);
    uint8_t lock[8]={0}; memcpy(guest+0x60000,lock,8);
    k=pipe_call(0x110a,1); k.ds=0x6000; k.dx=0; k.bx=0;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==1);
    k=pipe_call(0x1121,0x0001); k.dx=0x2345;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.dx==1 && k.ax==0x2345);
    pipe_fake.in_length=pipe_fake.in_at+64; cancel_request=true; memset(guest+0x60100,0xcc,64); fs_wr16(dta,0x0100);
    unsigned position=fs_rd32(sft+0x15);
    k=pipe_call(0x1108,64);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && pipe_fake.cancelled==1);
    CHECK(guest[0x60100]==0xcc && fs_rd32(sft+0x15)==position);
    cancel_request=false;
    /* COMMAND.COM duplicates handle 0 before a redirection: the first close
     * only drops the count, the last frees the slot (the pipe end stays). */
    fs_wr16(sft,2); k=pipe_call(0x1106,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && fs_rd16(sft)==1 && ifs->file[0].used);
    k=pipe_call(0x1106,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !fs_rd16(sft) && !ifs->file[0].used);
    CHECK(!dfv2_ifs_held(ifs));
    /* IN refuses write access and creation; OUT refuses a read-only open. */
    k=pipe_call(0x1116,0); k.arg=0x41; fs_wr16(sft,1);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !ifs->file[0].used);
    k=pipe_call(0x1117,0); k.arg=0;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !ifs->file[0].used);
    strcpy((char *)fn1,"C:\\CIUKI$\\OUT"); k=pipe_call(0x1116,0); k.arg=0x40;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !ifs->file[0].used);
    /* OUT: FreeCOM's ">" creates (3Ch); writes go out whole across partial
     * 1000-byte acceptances; a reader that went away is a short write. */
    fs_wr16(sft+2,2); k=pipe_call(0x1117,0); k.arg=0;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(ifs->file[0].pipe==DFV2_STDIO_OUT+1 && !memcmp(sft+0x20,"OUT        ",11));
    for (unsigned i=0;i<5000;i++) guest[0x64000+i]=(uint8_t)(i*31u+3u);
    fs_wr16(dta,0x4000); k=pipe_call(0x1109,5000);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==5000);
    CHECK(pipe_fake.out_length==5000 && !memcmp(pipe_fake.out,guest+0x64000,5000) && !(fs_rd16(sft+5)&0x0040u));
    k=pipe_call(0x1108,16);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !k.cx);
    pipe_fake.reader_gone=true; k=pipe_call(0x1109,100);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !k.cx && pipe_fake.out_length==5000);
    pipe_fake.reader_gone=false;
    k=pipe_call(0x1107,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && ifs->file[0].used);
    k=pipe_call(0x1106,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !ifs->file[0].used);
    /* Extended open (6Ch through 112Eh): IN only opens; OUT replace reports
     * "replaced". Lower case and other owned drives name the same pipe. */
    uint8_t *ext=guest+0x92000+DFV2_SDA_EXT_ACTION;
    strcpy((char *)fn1,"C:\\CIUKI$\\IN"); fs_wr16(ext,0x12); fs_wr16(ext+2,0); fs_wr16(ext+4,0); fs_wr16(sft,1);
    k=pipe_call(0x112e,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5);
    strcpy((char *)fn1,"D:\\ciuki$\\out"); fs_wr16(ext+4,1);
    k=pipe_call(0x112e,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && k.cx==3);
    CHECK(ifs->file[0].guest==3 && ifs->file[0].pipe==DFV2_STDIO_OUT+1);
    k=pipe_call(0x1106,0);
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !dfv2_ifs_held(ifs));
    /* FreeCOM's LFN helpers: 716Ch (lfn_creat's create-or-truncate) and
     * 7160h (getshortfilename) refuse the names, so FreeCOM falls back to
     * 3Ch/3Dh with the name as typed; no native file appears. */
    strcpy((char *)guest+0x98000,"c:\\ciuki$\\out");
    k=lfn_call(back,0x716c,1,0,0x12,0);
    CHECK((k.flags&1) && k.ax==5 && !ifs->file[0].used);
    k=lfn_call(back,0x7160,0,0x8001,0,0);
    CHECK((k.flags&1) && k.ax==3);
    struct fat_entry none; CHECK(vfs_stat(&table,"C:/CIUKI$",&none)==-FS_ENOENT);
    /* Only the bound end is a pipe; an unowned drive is never one. */
    ifs->stdio.bound=1u<<DFV2_STDIO_IN; strcpy((char *)fn1,"C:\\CIUKI$\\OUT"); fs_wr16(sft,1);
    k=pipe_call(0x1117,0); k.arg=0;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==3);
    strcpy((char *)fn1,"F:\\CIUKI$\\IN"); k=pipe_call(0x1116,0); k.arg=0x40;
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_CHAIN && k.ax==0x1116 && !ifs->file[0].used);
    ifs->stdio=(struct dfv2_ifs_stdio){0}; fs_wr16(sft,0);
    CHECK(ifs->stats.pipe_reads>=2 && ifs->stats.pipe_writes>=2 && ifs->stats.pipe_bytes-bytes_before==8192+808+5000);
    puts("fx-bc-dospipe IFS: PASS C:\\CIUKI$\\IN/OUT pipe-bound SFTs: full-count reads, end of input, partial writes, broken reader, dup/close counts, access rules, extended open, cancellation, unbound names");
}
#include "dos/layoutfind_test.inc"
#include "dos/device_paths_test.inc"
static void unified_drive_tests(bool devices_only) {
    setup();
    struct dos_unified u={0}; struct dfv2_ifs ifs; struct dfv2_backend back;
    struct dfv2_layout *l=&u.layout;
    l->cds=(struct dos_file_far){0,0x9000}; l->cds_count=26; l->cds_stride=88;
    l->sda=(struct dos_file_far){0,0x9200}; l->sda_bytes=0x78c;
    l->sft_count=1; l->slot[0]=(struct dos_file_far){0,0x9500};
    l->field[DFV2_DRIVE]=(struct dos_file_far){0x16,0x9200};
    l->drive_dpb=(struct dos_file_far){0,0x9300}; l->lol=(struct dos_file_far){0,0x9400};
    memset(guest+0x90000,0,88*26); memset(guest+0x92000,0,0x78c);
    memset(guest+0x93000,0,26*61); guest[0x92016]=2;
    for (unsigned g=0;g<3;g+=2) {
        uint8_t *c=guest+0x90000+88*g;
        c[0]=(uint8_t)('A'+g); c[1]=':'; c[2]='\\'; fs_wr16(c+0x43,0x4000); fs_wr16(c+0x4f,2);
        fs_wr16(c+0x47,g ? 0x8800 : 0x9700);
    }
    memset(guest+0x97000,0,61); guest[0x97017]=0xf0;
    uint8_t floppy[61]; memcpy(floppy,guest+0x97000,61);
    struct dfv2_ifs_host host={.mount=query_mount};
    dfv2_ifs_init(&ifs,&u,&ops,&host,1,fixture_generation); dfv2_ifs_backend(&ifs,&back);
    u.staged=l; CHECK(!back.prepare(back.arg,DFV2_EVENT_BIND,0x2000,0));
    back.commit(back.arg,DFV2_EVENT_BIND,0x2000); u.staged=0;
    CHECK(ifs.active && ifs.owned==12);
    unified_buffer_tests(&back);
    unified_pipe_tests(&back,&ifs);
    unified_lfn_tests(&back,&u);
    device_paths_tests(&back,&u);
    if (!devices_only) layout_ifs_tests(&back);
    CHECK(fs_rd16(guest+0x94000)==0 && fs_rd16(guest+0x94002)==0x9700);
    CHECK(!memcmp(floppy,guest+0x97000,0x19) && !memcmp(floppy+0x1d,guest+0x9701d,61-0x1d));
    /* Layout mutations can leave pending frees. DOS reports the native
     * allocatable count, not the raw FAT count before those frees commit. */
    uint64_t native_free_bytes=0; uint32_t native_cluster_bytes=0;
    OK(vfs_free_space(&table,2,&native_free_bytes,&native_cluster_bytes));
    CHECK(native_cluster_bytes==(uint32_t)volume.spc*512 &&
          !(native_free_bytes%native_cluster_bytes));
    uint64_t native_free=native_free_bytes/native_cluster_bytes;
    CHECK(native_free<=volume.clusters && native_free<=0xfffe);
    uint16_t dpb_free=vfs_free_space_known(&table,2) ? (uint16_t)native_free : 0xffff;
    for (unsigned drive=3;drive<=4;drive++) {
        const uint8_t *c=guest+0x90000+(drive-1)*88;
        CHECK(fs_rd16(c+0x43)==0x4000 && c[0x51]==2);
        static const uint16_t queries[]={0x4408,0x4409,0x440e,0x3200,0x1c00,0x3600,0x7302};
        for (unsigned i=0;i<sizeof(queries)/sizeof(queries[0]);i++) {
            struct dfv2_call k={.ax=queries[i],.bx=(uint16_t)drive,.dx=(uint16_t)drive,
                .cx=63,.es=0x9600,.di=0,.flags=0x203};
            struct dfv2_critical crit={0};
            CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&k,&crit)==DOS_FILE_DONE && !(k.flags&1) && !crit.raise);
            CHECK(ifs.request.deadline==UINT64_MAX && !ifs.request.deadline_at); /* fx-dosvm-beta1: no query budget */
            if (queries[i]==0x4408) CHECK(k.ax==1);
            else if (queries[i]==0x4409) CHECK(!(k.dx&0x1000));
            else if (queries[i]==0x440e) CHECK(!(k.ax&255));
            else if (queries[i]==0x3200) {
                uint8_t *dp=guest+((uint32_t)k.ds<<4)+k.bx;
                CHECK(!(k.ax&255) && dp[0]==drive-1 && fs_rd16(dp+2)==512 && dp[0x17]==0xf8);
                CHECK(dp[4]==volume.spc-1 && dp[8]==volume.fats && fs_rd16(dp+6)==volume.reserved);
                CHECK(fs_rd16(dp+0xb)==volume.data_sector && fs_rd16(dp+0xf)==volume.fat_sectors);
                CHECK(fs_rd16(dp+0xd)==volume.clusters+1 && fs_rd16(dp+0x1f)==dpb_free);
                CHECK(fs_rd16(c+0x45)==k.bx && fs_rd16(c+0x47)==k.ds);
            } else if (queries[i]==0x1c00) CHECK((k.ax&255)==volume.spc && k.cx==512 && guest[((uint32_t)k.ds<<4)+k.bx]==0xf8);
            else if (queries[i]==0x3600) CHECK(k.ax==volume.spc && k.cx==512 && k.bx<=k.dx);
            else CHECK(fs_rd16(guest+0x96000)==61 && fs_rd32(guest+0x96000+2+0x13)==0);
        }
    }
    for (unsigned i=0;i<2;i++) {
        struct dfv2_call k={.ax=i ? 0x1f00 : 0x1b00,.dx=26}; struct dfv2_critical crit={0};
        CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&k,&crit)==DOS_FILE_DONE);
        CHECK(i ? !(k.ax&255) : (k.ax&255)==volume.spc);
        CHECK(guest[((uint32_t)k.ds<<4)+k.bx+(i ? 0x17 : 0)]==0xf8);
    }
    drive_control_tests(&back);
    /* A: and unsupported character IOCTL subfunctions chain byte-for-byte. */
    for (unsigned i=0;i<2;i++) {
        struct dfv2_call k={.ax=i ? 0x440c : 0x4408,.bx=i ? 3 : 1,.flags=0x203},old=k;
        struct dfv2_critical crit={0}; CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&k,&crit)==DOS_FILE_CHAIN);
        CHECK(!memcmp(&k,&old,sizeof(k)));
    }
    struct dfv2_call short_buffer={.ax=0x7302,.dx=3,.cx=62,.es=0x9600,.flags=0x202};
    struct dfv2_critical buffer_crit={0};
    CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&short_buffer,&buffer_crit)==DOS_FILE_DONE &&
          (short_buffer.flags&1) && short_buffer.ax==24);
    struct dfv2_call redirector_space={.ax=0x110c,.es=0x9000,.di=2*88};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&redirector_space,&buffer_crit)==DOS_FILE_DONE &&
          !(redirector_space.flags&1) && (redirector_space.ax>>8)==0xf8 &&
          (redirector_space.ax&255)==volume.spc && redirector_space.cx==512);
    /* The same IFS mkdir used after De-ICE's legacy query sequence. */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\DOOMS");
    struct dfv2_call k={.ax=0x1103}; struct dfv2_critical crit={0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    struct fat_entry ent; OK(vfs_stat(&table,"C:/DOOMS",&ent)); CHECK(ent.attr&FAT_ATTR_DIR);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"D:\\DENIED"); k=(struct dfv2_call){.ax=0x1103};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5);
    ifs.view[3].generation^=1;
    k=(struct dfv2_call){.ax=0x3200,.dx=4}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==21);
    CHECK(crit.raise && (crit.ax&255)==3); /* stale D: reports D: (a media change, not elapsed time) */
    ifs.view[3].generation^=1;
    /* fx-redsd D1: on the read-only D: view, 6Ch (112Eh) action 11h for reading opens an existing file (CX=1,
     * opened), as 716Ch does; a missing name there is error 5 (the create is refused), and write access stays 5. */
    { int made=vfs_open(&native_table,"C:/RO.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(made>=0);
      OK(vfs_close(&native_table,made)); }
    uint8_t *ro_sft=guest+0x95000,*ro_ext=guest+0x92000+DFV2_SDA_EXT_ACTION;
    static const struct { const char *name; uint16_t mode; uint16_t code; } ro_opens[]={
        {"D:\\RO.DAT",0x40,0},{"D:\\NOFILE.DAT",0x40,5},{"D:\\RO.DAT",0x42,5}};
    for (unsigned n=0;n<3;n++) {
        strcpy((char *)guest+0x92000+DFV2_SDA_FN1,ro_opens[n].name);
        memset(ro_sft,0,59); fs_wr16(ro_sft,1); fs_wr16(ro_sft+0x31,0x2000);
        fs_wr16(ro_ext,0x11); fs_wr16(ro_ext+2,0); fs_wr16(ro_ext+4,ro_opens[n].mode);
        k=(struct dfv2_call){.ax=0x112e,.es=0x9500}; crit=(struct dfv2_critical){0};
        CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !crit.raise);
        if (!ro_opens[n].code) {
            CHECK(!(k.flags&1) && k.cx==1);
            k=(struct dfv2_call){.ax=0x1106,.es=0x9500}; CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
        } else CHECK((k.flags&1) && k.ax==ro_opens[n].code);
    }
    CHECK(!ifs.file[0].used);   /* the slot of SFT 9500:0000 is released by the close */
    /* fx-redsd D2: the redirector MKDIR of an existing name is error 5 with
     * no critical error, also once the volume is write-protected; a new
     * name there is the write-protect critical error (19, DI 00h, C:). */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\DOOMS"); k=(struct dfv2_call){.ax=0x1103}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !crit.raise);
    OK(vfs_flush_drive(&native_table,2)); fat_revoke_write(&volume,"write_protected",0); unsigned written=writes;
    k=(struct dfv2_call){.ax=0x1103}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==5 && !crit.raise);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\WPNEW"); k=(struct dfv2_call){.ax=0x1103}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && (k.flags&1) && k.ax==19);
    CHECK(crit.raise && crit.di==0 && (crit.ax&255)==2 && writes==written);
    volume.readonly=false; volume.readonly_reason=0;   /* the tab moves back: the teardown unmounts cleanly */
    back.destroy(back.arg); teardown();
    puts("fx-dosdrive unified IFS: PASS local C/D queries, resident DPBs/CDS/LoL, read-only D, floppy/unknown chaining, installer mkdir");
}
#include "dos_managed_capacity_test.inc"
/* fx-redsd D2 (lead decision 2026-11-23): an existing name is reported
 * before the volume's write protection, as Windows 98 (CreateDirectory
 * ERROR_ALREADY_EXISTS) and NT FASTFAT: INT 21h MKDIR of an existing name
 * is error 5 (Ralf Brown's list, AH=39h: errors 03h/05h) with no INT 24h,
 * create-new of an existing file error 80, and an open of an existing file
 * for reading (AH=6Ch action 11h) succeeds; only a change of a missing name
 * raises the write-protect critical error (19, cause 0). */
static void write_protect_tests(void) {
    setup();
    struct dos_file_frame f=path_call(0x3900,"C:/EXIST"); CHECK(!(f.flags&1));
    close_file(create_file("C:/EXIST.DAT"));
    unsigned before=callbacks;
    f=path_call(0x3900,"C:/EXIST"); CHECK((f.flags&1) && f.ax==5 && callbacks==before);
    f=path_call(0x3900,"C:/EXIST.DAT"); CHECK((f.flags&1) && f.ax==5 && callbacks==before);
    /* fx-redsd D1: on the read-only D: view (the same volume), 6Ch action 11h for reading opens an existing file
     * (CX=1, opened) and its close writes nothing; a missing name is error 5, read/write access stays 5. */
    unsigned clean=writes;
    path_set("D:/EXIST.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x40; f.cx=0; f.dx=0x11; f=call(f);
    CHECK(!(f.flags&1) && f.cx==1); close_file(f.ax); CHECK(writes==clean);
    path_set("D:/NOFILE.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x40; f.cx=0; f.dx=0x11; f=call(f); CHECK((f.flags&1) && f.ax==5);
    path_set("D:/EXIST.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x42; f.cx=0; f.dx=0x11; f=call(f); CHECK((f.flags&1) && f.ax==5);
    /* The medium becomes write-protected clean (what was written is on it), as a floppy whose tab is moved. */
    OK(vfs_flush_drive(&table,2)); fat_revoke_write(&volume,"write_protected",0); CHECK(volume.readonly);
    unsigned written=writes;
    f=path_call(0x3900,"C:/EXIST"); CHECK((f.flags&1) && f.ax==5 && callbacks==before);
    f=path_call(0x3900,"C:/EXIST.DAT"); CHECK((f.flags&1) && f.ax==5 && callbacks==before);
    f=path_call(0x5b00,"C:/EXIST.DAT"); CHECK((f.flags&1) && f.ax==80 && callbacks==before);
    path_set("C:/EXIST.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x40; f.cx=0; f.dx=0x11; f=call(f);
    CHECK(!(f.flags&1) && f.cx==1 && callbacks==before); close_file(f.ax);
    path_set("C:/NEWDIR"); f=frame(0x3900); f.dx=0x100; f.cx=0;
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_PENDING && callbacks==before+1);
    CHECK(dos_file_complete(&bridge,callback_token,3,&f)==DOS_FILE_DONE && f.ax==83 && (f.flags&1));
    struct dos_file_frame query=frame(0x5900); query.bx=0; query=call(query); CHECK(query.ax==19);
    CHECK(writes==written);
    volume.readonly=false; volume.readonly_reason=0;   /* the tab moves back: the teardown unmounts cleanly */
    teardown();
    puts("fx-redsd D2 DOS file API: PASS MKDIR/create-new of an existing name before write protection (5/80, no INT 24h), "
         "OPEN_ALWAYS read open, write-protect critical error only for a new name");
}
static bool protected_readonly;
static uint32_t protected_address(void *arg,uint16_t selector,uint16_t offset) {
    (void)arg;return selector==0x87?0x50000u+offset:((uint32_t)selector<<4)+offset;
}
static bool protected_check(void *arg,uint16_t selector,uint16_t offset,size_t bytes,bool write) {
    (void)arg;
    return selector!=0x87 || (offset<=0x200 && bytes<=0x200u-offset && !(write&&protected_readonly));
}
#include "dos_file_lfn_win16_test.inc"
static void protected_file_tests(void) {
    setup();bridge.protected_address=protected_address;bridge.protected_check=protected_check;
    strcpy((char *)guest+0x50020,"C:\\W16FILE.DAT");
    struct dos_file_frame f=frame(0x3c00);f.ds=0x87;f.dx=0x20;f.cx=0;f=call(f);
    CHECK(!(f.flags&1));unsigned handle=f.ax;
    memcpy(guest+0x50100,"Win16",5);f=frame(0x4000);f.ds=0x87;f.dx=0x100;f.cx=5;f.bx=(uint16_t)handle;f=call(f);
    CHECK(!(f.flags&1)&&f.ax==5);f=seek_file(handle,0,0);CHECK(!(f.flags&1));
    memset(guest+0x50100,0,5);f=frame(0x3f00);f.ds=0x87;f.dx=0x100;f.cx=5;f.bx=(uint16_t)handle;
    protected_readonly=true;f=call(f);CHECK(f.flags&1);CHECK(!guest[0x50100]);
    protected_readonly=false;f=frame(0x3f00);f.ds=0x87;f.dx=0x100;f.cx=5;f.bx=(uint16_t)handle;f=call(f);
    CHECK(!(f.flags&1)&&f.ax==5&&!memcmp(guest+0x50100,"Win16",5));
    f=frame(0x4000);f.ds=0x87;f.dx=0x1fe;f.cx=5;f.bx=(uint16_t)handle;f=call(f);CHECK(f.flags&1);
    close_file(handle);teardown();puts("PASS Win16 protected-selector DOS create/write/seek/read, rights and limits");
}
/* fx-vcache: the same real DOS bridge over a shared physical FAT volume. */
static void vcache_close_tests(void) {
    device.logical=false; setup(); cache.writer_online=true;
    unsigned h=create_file("C:/CACHED.DAT");
    memset(guest+0x50400,0x63,16);
    struct dos_file_frame f=transfer_file(0x4000,h,16); CHECK(!(f.flags&1) && f.ax==16);
    close_file(h);
    struct cache_completion state; OK(cache_completion(&cache,&device,&state));
    CHECK(state.incomplete && state.accepted>state.durable);
    struct fat_entry e; OK(vfs_stat(&native_table,"C:/CACHED.DAT",&e)); CHECK(e.size==16);
    f=path_call(0x3d42,"C:/CACHED.DAT"); CHECK(!(f.flags&1)); h=f.ax;
    f=frame(0x6800); f.bx=(uint16_t)h; f=call(f); CHECK(!(f.flags&1));
    OK(cache_completion(&cache,&device,&state)); CHECK(!state.incomplete && state.accepted==state.durable);
    close_file(h);
    cache_invalidate(&cache,&device,false);
    OK(vfs_stat(&native_table,"C:/CACHED.DAT",&e));
    uint8_t bytes[16]; size_t got; OK(fat_read(&volume,&e,0,bytes,16,&got)); CHECK(got==16);
    for (unsigned i=0;i<16;i++) CHECK(bytes[i]==0x63);
    path_set("C:/SYNC.DAT"); f=frame(0x6c00); f.si=0x100; f.bx=0x4042; f.cx=0; f.dx=0x11;
    f=call(f); CHECK(!(f.flags&1)); h=f.ax;
    memset(guest+0x50400,0x73,16); f=transfer_file(0x4000,h,16); CHECK(!(f.flags&1) && f.ax==16);
    OK(cache_completion(&cache,&device,&state)); CHECK(!state.incomplete);
    close_file(h);
    OK(cache_completion(&cache,&device,&state)); CHECK(!state.incomplete);
    teardown(); device.logical=true;
    puts("PASS VCACHE DOS physical close buffered; 68h and 6Ch auto-commit including close durable");
}
#include "dos/dosclose_test.inc"
#include "dos/fatalias_test.inc"
int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--fatalias")) {
        fatalias_dos_tests(); fatalias_live_tests(); fatalias_early_tests(); assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--fatalias-live")) {
        fatalias_live_tests(); assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--fatalias-early")) {
        fatalias_early_tests(); assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--vcache")) {
        vcache_close_tests(); assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); return 0;
    }
    /* fx-dosclose: --dosclose-owner closes the owner before the unrelated files. */
    if (argc==2 && !strncmp(argv[1],"--dosclose",10)) {
        const char *m=argv[1]+10;
        if (!*m) dosclose_tests();
        else if (!strcmp(m,"-owner")) dosclose_bridge_tests(true);
        else if (!strcmp(m,"-unrelated")) dosclose_bridge_tests(false);
        else if (!strcmp(m,"-ifs-owner")) dosclose_ifs_tests(true);
        else if (!strcmp(m,"-ifs-unrelated")) dosclose_ifs_tests(false);
        else if (!strcmp(m,"-ifs-write-through")) dosclose_ifs_write_through();   /* fx-dosclose4 */
        else return 2;
        assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--devices")) {
        unified_drive_tests(true); device.logical=false; unified_drive_tests(true);
        assert(!blk_request_pool_host_cleanup()); assert(!allocations_live); fflush(stdout); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--win16")){protected_file_tests();win16_lfn_tests();assert(!blk_request_pool_host_cleanup());assert(!allocations_live);return 0;}
    bool continuation=argc==2 && !strcmp(argv[1],"--continuation");
    setup(); resident_allocations=1; frame_tests(); state_tests(); mutation_tests(); sharing_tests(); search_tests(); device_tests(); error_tests(continuation); wait_tests(); trace_tests(); CHECK(aborts==1); teardown();
    if (!continuation) {
        setup(); drive_control_tests(0); h50_nls(); h50_fcbs(); h50_internal(); teardown();
        setup(); h50_hook(); teardown();
        setup(); h50_partial_retry(); teardown();
        write_protect_tests(); vcache_close_tests(); dosclose_tests();
    }
    provider_tests(); managed_capacity_ifs_tests(); alias_tests(); failure_and_cycle_tests(); d48_fixture_tests();
    if (continuation) continuation_tests();
    printf("PASS dos_file_api %s checks=%u reads=%u writes=%u flushes=%u bridge_bytes=%zu\n",continuation ? "H49-continuation" : "H50",checks,reads,writes,barriers,sizeof(bridge));
    if (!continuation) {
        merged_search_tests(); merged_discard_identity_tests(); forced_private_mount_tests(); unified_drive_tests(false);
        /* LFN hints and replacement metadata must also cross physical FAT
         * transaction publication, beyond the private logical provider. */
        device.logical=false; unified_drive_tests(false); device.logical=true;
        fatalias_dos_tests(); fatalias_live_tests(); fatalias_early_tests();
    }
    assert(!blk_request_pool_host_cleanup()); assert(!allocations_live);
    puts("PASS dos_file_api final cleanup: zero live allocations and transport requests");
    fflush(stdout);
    return 0;
}
