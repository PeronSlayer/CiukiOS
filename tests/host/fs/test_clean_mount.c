/* SPDX-License-Identifier: GPL-2.0-only
 * fx-t23logs D3 (lead decision 2026-11-22): Windows 98 trusts a FAT32 volume
 * whose last session ended cleanly (FAT[1] ClnShutBit and HrdErrBit set,
 * fatgen103) and takes its free count from FSInfo; ScanDisk runs at start
 * only after an improper shutdown or a hard error. The trial machine's 59 GB
 * C: stayed read-only for 7.6 s on every clean start (boots 57-59: "[scandisk]
 * progress drive=C state=1 ... free_count clusters=15599902 ... system volume
 * settle ... ms=7624", then the "ScanDisk has finished checking drive C:"
 * notice). Production storage boot path on a sparse 4 GiB virtual disk
 * (1,046,523 clusters, above the lazy-mount size); no image allocation. */
#define main budget_fixture_main
#define klog budget_fixture_log
#include "test_mount_budget.c"
#undef klog
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
struct ciuki_boot_info g_boot;
static unsigned clean_records, scan_records, settle_records;
static char clean_line[256];
void klog(const char *fmt,...)
{
    char line[256]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strstr(line,"[storage] clean_mount")) { clean_records++; snprintf(clean_line,sizeof(clean_line),"%s",line); }
    if (strstr(line,"[scandisk] progress")) scan_records++;
    if (strstr(line,"system volume settle")) settle_records++;
}
static int disk_read(struct blkdev *d,uint64_t lba,uint32_t n,void *out)
{
    struct media *m=d->ctx;
    if (lba>=2048) return read_blocks(&m->dev,lba-2048,n,out);
    assert(n==1); memset(out,0,512);
    if (!lba) {
        uint8_t *b=out; b[446]=0x80; b[450]=0x0c;
        fs_wr32(b+454,2048); fs_wr32(b+458,m->total); fs_wr16(b+510,0xaa55);
    }
    return 0;
}
static int disk_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf)
{ struct media *m=d->ctx; assert(lba>=2048); return write_blocks(&m->dev,lba-2048,n,buf); }
static int disk_flush(struct blkdev *d)
{ struct media *m=d->ctx; return flush_blocks(&m->dev); }
static struct blkdev disk;
static struct storage_volume *boot(struct media *m)
{
    disk=m->dev; disk.capacity+=2048; disk.read=disk_read; disk.write=disk_write; disk.flush=disk_flush;
    clean_records=scan_records=settle_records=0; clean_line[0]=0;
    struct storage *s=storage_get(); assert(!storage_setup(s,64*1024));
    assert(!storage_add_disk(s,0,&disk));
    storage_scandisk_policy(s,0,false);
    return &s->volumes[2];
}
static void finish(void)
{ storage_destroy(storage_get()); assert(!fs_host_memory_live()); }
int main(void)
{
    struct media m;
    /* 1. The trial: a clean C: with the exact FSInfo count of its clean
     * shutdown. No census, writable at the boot services, no ScanDisk state
     * (the desktop's notice reads it), a few header/root sectors read. */
    /* m.logs: root, SYSTEM, LOGS and a two-cluster BOOT.LOG use clusters 2-6. */
    init(&m,4,8); m.logs=true; m.fsinfo_free=m.clusters-5;
    struct storage_volume *v=boot(&m);
    struct storage *s=storage_get();
    assert(!v->fat.mount_pending && !v->fat.census && !v->fat.scan_deferred && v->fat.scan_complete && v->fat.scan_fast);
    assert(!v->fat.free_unknown && v->fat.free_clusters==m.clusters-5);
    assert(clean_records==1 && strstr(clean_line,"source=fsinfo"));
    unsigned mount_sectors=m.read_sectors;
    assert(!storage_enable_write(s,2));
    storage_system_volume_settle(s,v);
    assert(!v->fat.readonly && v->fat.writable_session && v->scan_state==CIUKI_SCAN_IDLE);
    assert(!scan_records && !settle_records && v->fat.free_clusters==m.clusters-5);
    /* Header, FSInfo, FAT[0..1] of both copies and the root probes with the
     * cache's read-ahead: 277 sectors in 11 commands here; the census read
     * both FATs (2 x 8193 sectors) before the volume became writable. */
    assert(m.read_sectors<512 && m.reads<32 && m.read_sectors*16<2*m.fat);
    printf("PASS fx-t23logs D3 clean C: writable at once from FSInfo (free=%u), mount read %u sectors (census: %u), no ScanDisk state or notice\n",
           v->fat.free_clusters,mount_sectors,2*m.fat);
    finish();

    /* 2. Clean, FSInfo count unknown (0xFFFFFFFF): writable at once; the free
     * space is counted in the background (fx-sshdisk Part B), exact. */
    init(&m,4,8); m.logs=true; m.invalid_hints=true;
    v=boot(&m);
    assert(!v->fat.mount_pending && v->fat.free_unknown && clean_records==1 && strstr(clean_line,"source=counting"));
    assert(!storage_enable_write(s,2));
    assert(!v->fat.readonly && !v->fat.mount_pending && v->fat.census && v->scan_state==CIUKI_SCAN_IDLE);   /* a free count, not a check */
    for (unsigned turn=0; v->fat.census && turn<100000; turn++) { v->census_next_ms=0; (void)storage_census_service(s,fs_now_ms()); }
    assert(!v->fat.census && !v->fat.free_unknown && !v->fat.readonly && !scan_records);
    assert(v->fat.free_clusters==m.clusters-5);
    printf("PASS fx-t23logs D3 clean C: with an unknown FSInfo count is writable at once, counted in the background (free=%u)\n",v->fat.free_clusters);
    finish();

    /* 3. Not shut down properly (FAT[1] ClnShutBit clear): the census and
     * its ScanDisk state stay; the boot services wait for it (settle). */
    init(&m,4,8); m.logs=true; m.dirty=true; m.fsinfo_free=m.clusters-5;
    v=boot(&m);
    assert(v->fat.mount_pending && v->fat.readonly && v->fat.census && !clean_records);
    assert(!storage_enable_write(s,2) && v->scan_state==CIUKI_SCAN_CHECKING && scan_records==1);
    storage_system_volume_settle(s,v);
    assert(!v->fat.mount_pending && !v->fat.readonly && settle_records==1);
    puts("PASS fx-t23logs D3 dirty C: keeps the read-only check, its progress and the settle before the services");
    finish();

    /* 4. Clean, but an untrusted compaction redo log in the root: the probe
     * fails closed as the census does (read-only, no write session). */
    init(&m,4,8); m.fsinfo_free=m.clusters-2; m.large_directory=true; m.defrag_log=true;
    v=boot(&m);
    assert(!clean_records && !v->fat.mount_pending && !v->fat.census && !v->fat.scan_complete && v->fat.readonly);
    assert(storage_enable_write(s,2)==-FS_EROFS && !m.writes);
    puts("PASS fx-t23logs D3 clean C: with an untrusted redo log fails closed (no trust, no writes)");
    finish();
    return 0;
}
