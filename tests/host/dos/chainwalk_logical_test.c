/* fx-dosvm-beta1: a cold read deep into a 26 MB file on a logical provider
 * (the DOS VM's private C:, FAT16 with 2 KiB clusters) costs one provider
 * read per FAT sector of chain entries, not one per entry. Shadow Warrior's
 * 4-byte read near the end of SW.GRP (26,056,769 bytes) walked 12,144 links
 * through the provider, held C: for 2 s and ended in INT 24h (f6cf25f5 under
 * load, 71d79b43 quiet). Independent model: an in-memory logical blkdev
 * charges 165 us of request time per read (the measured per-link cost on
 * QEMU), production FAT/VFS. No game bytes. SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
#define SECTORS 131072u                 /* 64 MiB */
#define FILE_BYTES 26056769u            /* SW.GRP */
#define READ_COST_US 165u
static uint8_t *disk;
static uint64_t clock_us, fat_lo, fat_hi;
static unsigned reads, fat_reads;
static int dev_read(struct blkdev *d,uint64_t lba,uint32_t n,void *b) {
    CHECK(!blkdev_range(d,lba,n)); reads++; clock_us+=READ_COST_US;
    if (lba>=fat_lo && lba<fat_hi) fat_reads++;
    memcpy(b,disk+lba*512,(size_t)n*512); return 0;
}
static int dev_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *b) {
    CHECK(!blkdev_range(d,lba,n)); memcpy(disk+lba*512,b,(size_t)n*512); return 0;
}
static int dev_flush(struct blkdev *d) { (void)d; return 0; }
static struct blkdev dev={.read=dev_read,.write=dev_write,.flush=dev_flush,.capacity=SECTORS,.sector_size=512,
    .write_cache_state=BLKDEV_CACHE_DISABLED,.logical=true};
/* fx-fatwindow: the provider's owner attaches the window (production: the
 * dos_file_volume); this test owns the provider, so it attaches its own. */
static struct blkdev_fat_window window;
static struct block_cache cache;
static struct fat_volume vol;
static struct vfs space;
static struct vfs_table table;
static uint64_t now(void *a) { (void)a; return clock_us; }
static void pause_(void *a) { (void)a; clock_us+=1000; }
/* FAT16, 512-byte sectors, 4 sectors per cluster, 2 FATs of 128 sectors,
 * 512 root entries: 32,695 clusters, the private C:'s cluster size. */
static void format(void) {
    memset(disk,0,(size_t)SECTORS*512); uint8_t *b=disk;
    b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIUKIVM ",8);
    fs_wr16(b+11,512); b[13]=4; fs_wr16(b+14,1); b[16]=2; fs_wr16(b+17,512); fs_wr16(b+19,0);
    b[21]=0xf8; fs_wr16(b+22,128); fs_wr16(b+24,63); fs_wr16(b+26,16); fs_wr32(b+32,SECTORS);
    b[38]=0x29; fs_wr32(b+39,0x5e1a1); memcpy(b+43,"PRIVATE C  ",11); memcpy(b+54,"FAT16   ",8);
    b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(disk+(1+i*128)*512,0xfff8); fs_wr16(disk+(1+i*128)*512+2,0xffff); }
}
static uint8_t pattern(uint32_t i) { return (uint8_t)(i*131u+(i>>9)*7u+(i>>17)); }
static void mount(void) {
    OK(cache_init(&cache,1u<<20)); OK(fat_mount(&vol,&cache,&dev,0,SECTORS,true));
    CHECK(vol.type==16 && vol.spc==4 && !vol.readonly);
    fat_lo=vol.start+vol.reserved; fat_hi=fat_lo+(uint64_t)vol.fats*vol.fat_sectors;
    vfs_init(&space); OK(vfs_attach(&space,2,&vol)); OK(vfs_table_init(&space,&table,2));
}
static void unmount(void) {
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
}
/* Cold 4-byte read 8 bytes before the end, after a fresh mount. */
static unsigned cold_read(uint64_t *elapsed, unsigned *provider, unsigned *chain_steps) {
    mount();
    int h=vfs_open(&table,"C:/SW.GRP",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    struct fs_read_evidence evidence={0};
    struct vfs_request request={.deadline=UINT64_MAX,.now=now,.pause=pause_,.operation="read",.site="dos",
        .read_evidence=&evidence};
    struct fs_request_scope scope; fs_request_enter(&scope,&request); table.request=&request;
    uint64_t position, begin=clock_us; unsigned before=reads, fat_before=fat_reads;
    OK(vfs_seek(&table,h,FILE_BYTES-8,VFS_SEEK_SET,&position)); CHECK(position==FILE_BYTES-8);
    uint8_t got[4]; size_t done=0; OK(vfs_read(&table,h,got,sizeof(got),&done));
    fs_request_leave(&scope); table.request=0;
    *elapsed=clock_us-begin; *provider=reads-before; *chain_steps=evidence.chain_steps;
    unsigned fat=fat_reads-fat_before;
    CHECK(done==4); for (unsigned i=0;i<4;i++) CHECK(got[i]==pattern(FILE_BYTES-8+i));
    OK(vfs_close(&table,h)); unmount(); /* the clean-bit update reads FAT too */
    return fat;
}
int main(void) {
    disk=calloc(SECTORS,512); CHECK(disk); format(); blkdev_fat_window_attach(&dev,&window); mount();
    int h=vfs_open(&table,"C:/SW.GRP",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    static uint8_t chunk[65536];
    for (uint32_t pos=0;pos<FILE_BYTES;) {
        size_t n=FILE_BYTES-pos<sizeof(chunk) ? FILE_BYTES-pos : sizeof(chunk), done=0;
        for (size_t i=0;i<n;i++) chunk[i]=pattern(pos+(uint32_t)i);
        OK(vfs_write(&table,h,chunk,n,&done)); CHECK(done==n); pos+=(uint32_t)n;
    }
    OK(vfs_close(&table,h)); unmount();
    /* Cold: a fresh mount, no cache, no chain record, no open description. */
    uint32_t links=(FILE_BYTES+2047)/2048, fat_sectors=(links*2+511)/512+1;
    uint64_t elapsed; unsigned provider, steps;
    unsigned fat=cold_read(&elapsed,&provider,&steps);
    printf("fx-dosvm-beta1 cold 4-byte read at %u of %u: links=%u chain_steps=%u provider_reads=%u fat_reads=%u fat_sectors=%u model_ms=%llu window_hits=%u\n",
           FILE_BYTES-8,FILE_BYTES,links,steps,provider,fat,fat_sectors,
           (unsigned long long)(elapsed/1000u),window.hits);
    CHECK(dev.fat_window==&window);
    CHECK(fat<=fat_sectors+2);           /* one provider read per FAT sector of entries */
    CHECK(elapsed<200000u);               /* well under the 2 s hold that ended in INT 24h */
    /* fx-fatwindow: a logical provider without a window (none attached, or
     * its owner detached it) still reads correctly. fx-q3io: the walk itself
     * decodes every link of the FAT sector it holds, so even without the
     * window it reads each FAT sector once per run of links in it, plus one
     * re-read per 512 decodes (the held copy never outlives a preemption
     * point); before, it read one sector per link. */
    blkdev_fat_window_detach(&dev,&window); CHECK(!dev.fat_window);
    unsigned direct=cold_read(&elapsed,&provider,&steps);
    printf("fx-fatwindow no window: chain_steps=%u fat_reads=%u model_ms=%llu\n",steps,direct,(unsigned long long)(elapsed/1000u));
    CHECK(steps>=links-1 && direct<=fat_sectors+links/512u+2u);
    blkdev_fat_window_attach(&dev,&window); mount();
    /* A write through the volume retires the windowed sector it changed. */
    uint64_t position; uint8_t got[4]; size_t done=0;
    h=vfs_open(&table,"C:/SW.GRP",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(h>=0);
    OK(vfs_seek(&table,h,FILE_BYTES,VFS_SEEK_SET,&position));
    memset(chunk,0x5a,4096); OK(vfs_write(&table,h,chunk,4096,&done)); CHECK(done==4096);
    OK(vfs_seek(&table,h,FILE_BYTES,VFS_SEEK_SET,&position));
    memset(chunk,0,4096); OK(vfs_read(&table,h,chunk,4096,&done)); CHECK(done==4096 && chunk[0]==0x5a && chunk[4095]==0x5a);
    OK(vfs_close(&table,h)); unmount(); mount();
    h=vfs_open(&table,"C:/SW.GRP",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    OK(vfs_seek(&table,h,FILE_BYTES+4000,VFS_SEEK_SET,&position)); OK(vfs_read(&table,h,got,4,&done));
    CHECK(done==4 && got[0]==0x5a && got[3]==0x5a);
    OK(vfs_close(&table,h)); unmount(); free(disk);
    puts("PASS fx-dosvm-beta1 logical FAT window: cold deep read of a 26 MB file, written extension remounted; fx-fatwindow: attached by the owner, direct reads without one");
    return 0;
}
