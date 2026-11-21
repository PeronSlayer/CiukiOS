/* fx-sshdisk Part B: every path that leaves a mounted FAT volume with an
 * unknown free count (FSInfo FSI_Free_Count 0xFFFFFFFF, no FSInfo, FAT12/16
 * deferred mounts, the boot-time ScanDisk repair and remount, dirty
 * recovery, Skip/lazy census, aborted census, removable media, the explicit
 * ownership scan used by defrag) must end with an exact count, and
 * fat_free_estimate must never answer 0 for "unknown".
 * Oracle: the active FAT read raw from the image (fatgen103 entry layout).
 * Usage: test_freespace CASE IMAGE   (images made by test_freespace.py)
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include "fake.h"
#include "scandisk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
#define OK(x) do { int result_=(x); checks++; if (result_) { fprintf(stderr,"FAIL %s:%d: %s => %d\n",__FILE__,__LINE__,#x,result_); exit(1); } } while (0)

static struct fake media;
struct geo { unsigned type, spc, reserved, fats, fat_sectors, data, clusters, fsinfo; };
static struct geo geo(void)
{
    uint8_t b[512]; OK(fake_raw_read(&media,0,b));
    struct geo g={0};
    g.spc=b[13]; g.reserved=fs_rd16(b+14); g.fats=b[16];
    unsigned roots=(fs_rd16(b+17)*32u+511u)/512u;
    uint32_t total=fs_rd16(b+19) ? fs_rd16(b+19) : fs_rd32(b+32);
    g.fat_sectors=fs_rd16(b+22) ? fs_rd16(b+22) : fs_rd32(b+36);
    g.data=g.reserved+g.fats*g.fat_sectors+roots;
    g.clusters=(total-g.data)/g.spc;
    g.type=g.clusters<4085 ? 12 : g.clusters<65525 ? 16 : 32;
    g.fsinfo=g.type==32 ? fs_rd16(b+48) : 0;
    return g;
}
static uint32_t raw_entry(const struct geo *g, unsigned copy, uint32_t c)
{
    uint32_t off=g->type==12 ? c+c/2 : c*(g->type/8);
    uint8_t b[1024]; uint64_t lba=g->reserved+(uint64_t)copy*g->fat_sectors+off/512;
    OK(fake_raw_read(&media,lba,b)); if (off%512==511) OK(fake_raw_read(&media,lba+1,b+512));
    unsigned o=off%512;
    if (g->type==32) return fs_rd32(b+o)&0x0fffffffu;
    if (g->type==16) return fs_rd16(b+o);
    uint16_t x=(uint16_t)(b[o]|(b[o+1]<<8)); return c&1 ? x>>4 : x&0xfff;
}
static void raw_set(const struct geo *g, uint32_t c, uint32_t value)
{
    CHECK(g->type!=12);
    uint32_t off=c*(g->type/8);
    for (unsigned f=0;f<g->fats;f++) {
        uint8_t b[512]; uint64_t lba=g->reserved+(uint64_t)f*g->fat_sectors+off/512;
        OK(fake_raw_read(&media,lba,b));
        if (g->type==32) fs_wr32(b+off%512,(fs_rd32(b+off%512)&0xf0000000u)|value);
        else fs_wr16(b+off%512,(uint16_t)value);
        OK(fake_raw_write(&media,lba,b));
    }
}
static uint32_t oracle_free(void)
{
    struct geo g=geo(); uint32_t free=0;
    for (uint32_t c=2;c<g.clusters+2;c++) if (!raw_entry(&g,0,c)) free++;
    return free;
}
static uint32_t fsinfo_free(void)
{
    struct geo g=geo(); uint8_t b[512]; if (!g.fsinfo) return oracle_free(); /* FAT12/16: no FSInfo */
    OK(fake_raw_read(&media,g.fsinfo,b));
    return fs_rd32(b+488);
}
static void fsinfo_set(uint32_t free, bool break_signature)
{
    struct geo g=geo(); uint8_t b[512]; if (!g.fsinfo) return;
    OK(fake_raw_read(&media,g.fsinfo,b));
    fs_wr32(b+488,free); fs_wr32(b+492,0xffffffffu);
    if (break_signature) fs_wr32(b,0);
    OK(fake_raw_write(&media,g.fsinfo,b));
}
static void mark_dirty(void)
{
    struct geo g=geo(); CHECK(g.type!=12);
    for (unsigned f=0;f<g.fats;f++) {
        uint8_t b[512]; uint64_t lba=g.reserved+(uint64_t)f*g.fat_sectors;
        OK(fake_raw_read(&media,lba,b));
        if (g.type==32) fs_wr32(b+4,fs_rd32(b+4)&~0x08000000u);
        else fs_wr16(b+2,(uint16_t)(fs_rd16(b+2)&~0x8000u));
        OK(fake_raw_write(&media,lba,b));
    }
}
/* A lost two-cluster chain near the end of the volume (no directory owns it). */
static void lost_chain(void)
{
    struct geo g=geo(); uint32_t a=g.clusters, b=g.clusters+1;
    CHECK(!raw_entry(&g,0,a) && !raw_entry(&g,0,b));
    raw_set(&g,a,b); raw_set(&g,b,g.type==32 ? 0x0fffffffu : 0xffffu);
}
static void exact(struct fat_volume *v, const char *where)
{
    bool known=false; uint32_t est=fat_free_estimate(v,&known);
    if (!v->readonly) OK(fat_commit(v));
    OK(cache_barrier(v->cache,v->dev)); /* the oracle reads the medium */
    uint32_t want=oracle_free();
    if (!known || est!=want) {
        fprintf(stderr,"FAIL %s: known=%u estimate=%u oracle=%u\n",where,known,est,want); exit(1);
    }
    checks++;
}
static void write_file(struct fat_volume *v, const char *name, size_t bytes)
{
    struct fat_entry e; OK(fat_create(v,0,name,FAT_ATTR_ARCHIVE,&e));
    static uint8_t data[256*1024]; memset(data,0x5a,sizeof(data));
    size_t done=0; CHECK(bytes<=sizeof(data));
    OK(fat_write(v,&e,0,data,bytes,&done)); CHECK(done==bytes);
}
static void census_finish(struct fat_volume *v)
{
    for (unsigned turns=0;v->census && turns<1000000;turns++) {
        int e=fat_census_step(v,64); CHECK(e>=0); if (e>0) break;
    }
    CHECK(!v->census);
}

int main(int argc, char **argv)
{
    CHECK(argc==3); OK(fake_open(&media,argv[2]));
    const char *name=argv[1];
    struct block_cache cache; struct fat_volume v;
    OK(cache_init(&cache,2*1024*1024));
    if (!strcmp(name,"unknown-full")) {
        /* Another system (or the old ScanDisk) left FSI_Free_Count unknown. */
        fsinfo_set(0xffffffffu,false);
        OK(fat_mount(&v,&cache,&media.dev,0,media.dev.capacity,true));
        exact(&v,"full mount over FSInfo unknown");
        write_file(&v,"GROW.BIN",200000);
        exact(&v,"after a write");
        OK(fat_unmount(&v));
        CHECK(fsinfo_free()==oracle_free());
    } else if (!strcmp(name,"no-fsinfo")) {
        fsinfo_set(0xffffffffu,true);
        OK(fat_mount(&v,&cache,&media.dev,0,media.dev.capacity,true));
        exact(&v,"full mount without a valid FSInfo");
        OK(fat_unmount(&v));
    } else if (!strcmp(name,"boot42")) {
        /* The trial-machine sequence: dirty C: with lost clusters, the
         * scheduled boot-time ScanDisk repair (FIX), then the full remount
         * and the FAT write gate (remount_from_disk + fat_enable_write). */
        lost_chain(); mark_dirty();
        struct ciuki_scandisk r; memset(&r,0,sizeof(r)); r.drive=2; r.flags=CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_AT_START;
        OK(scandisk_run(&media.dev,&r));
        CHECK(r.lost_chains==1 && r.lost_clusters==2 && r.salvaged_files==1);
        CHECK(fsinfo_free()==r.free_clusters && r.free_clusters==oracle_free());
        OK(fat_mount(&v,&cache,&media.dev,0,media.dev.capacity,true));
        exact(&v,"after the boot-time repair and the full remount");
        write_file(&v,"UPDATE.CUP",250000); /* the update stage that was refused -28 */
        exact(&v,"after the staged write");
        OK(fat_unmount(&v));
        CHECK(fsinfo_free()==oracle_free());
        /* An older engine's FSInfo "unknown" after the repair: the remount
         * itself must still produce an exact count. */
        fsinfo_set(0xffffffffu,false); mark_dirty();
        OK(fat_mount(&v,&cache,&media.dev,0,media.dev.capacity,true));
        exact(&v,"remount over FSInfo unknown after repair");
        OK(fat_unmount(&v));
    } else if (!strcmp(name,"dirty-recovery")) {
        /* No ScanDisk (Esc / autoscan=0 is the lazy case): the FAT layer's
         * own dirty repair reclaims the lost chain with the count unknown. */
        lost_chain(); mark_dirty(); fsinfo_set(0xffffffffu,false);
        OK(fat_mount(&v,&cache,&media.dev,0,media.dev.capacity,true));
        CHECK(v.dirty_recovered && v.repaired_lost==2);
        exact(&v,"after the FAT layer's dirty recovery");
        OK(fat_unmount(&v));
        CHECK(fsinfo_free()==oracle_free());
    } else if (!strcmp(name,"lazy-census")) {
        /* Large C: (deferred mount): bound during the census, exact after;
         * an aborted census leaves a nonzero bound, never 0. */
        CHECK(media.dev.capacity>1048576u);
        fsinfo_set(0xffffffffu,false);
        OK(fat_mount_lazy(&v,&cache,&media.dev,0,media.dev.capacity));
        CHECK(v.mount_pending && v.census);
        bool known=true; uint32_t est=fat_free_estimate(&v,&known);
        CHECK(!known && est>=oracle_free());
        fat_census_end(&v); v.mount_pending=false;
        est=fat_free_estimate(&v,&known);
        CHECK(!known && est>0 && est>=oracle_free() && est<=v.clusters);
        OK(fat_unmount(&v)); cache_destroy(&cache); OK(cache_init(&cache,2*1024*1024));
        OK(fat_mount_lazy(&v,&cache,&media.dev,0,media.dev.capacity));
        census_finish(&v);
        exact(&v,"after the deferred census");
        OK(fat_enable_write(&v));
        write_file(&v,"LAZY.BIN",100000);
        exact(&v,"lazy volume after a write");
        OK(fat_unmount(&v));
        CHECK(fsinfo_free()==oracle_free());
    } else if (!strcmp(name,"scan-deferred")) {
        /* fat_prepare: the ownership proof deferred to fat_enable_write's
         * fat_scan (the defrag/CHKDSK scan); FAT12/16 keep no hint at all. */
        if (geo().type==32) fsinfo_set(0xffffffffu,false);
        OK(fat_prepare(&v,&cache,&media.dev,0,media.dev.capacity));
        bool known=true; uint32_t est=fat_free_estimate(&v,&known);
        if (!known) CHECK(est>0);
        OK(fat_enable_write(&v));
        exact(&v,"after the deferred ownership scan");
        OK(fat_scan(&v));
        exact(&v,"after an explicit scan");
        OK(fat_unmount(&v));
    } else if (!strcmp(name,"removable")) {
        if (geo().type==32) fsinfo_set(0xffffffffu,false);
        OK(fat_prepare_removable(&v,&cache,&media.dev,0,media.dev.capacity));
        OK(fat_enable_write_removable(&v));
        bool known=true; uint32_t est=fat_free_estimate(&v,&known);
        CHECK(est>0 && (known || v.census));
        census_finish(&v);
        exact(&v,"removable after its count");
        write_file(&v,"STICK.BIN",50000);
        exact(&v,"removable after a write");
        OK(fat_unmount(&v));
    } else { fprintf(stderr,"unknown case %s\n",name); return 2; }
    cache_destroy(&cache); fake_close(&media);
    printf("PASS free space %s: %u checks\n",name,checks);
    return 0;
}
