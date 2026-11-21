/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sshdisk: CHKDSK /F (and ScanDisk "Automatically fix errors") on a data
 * volume repairs now, offline, through the production storage layer: in use
 * (open file, current folder) answers EBUSY so the caller schedules; the
 * system volume is refused; afterwards the volume is published again under
 * the same letter, writable, with an exact free count; fsck.fat -n agrees.
 * Usage: test_scandisk_offline C.img unused.img D16.img */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../src/kernel/fs/scandisk.h"
#pragma clang diagnostic pop

static uint32_t fat16_free(struct fake *f)
{
    uint8_t b[512], s[512]; OK(fake_raw_read(f,0,b));
    uint32_t reserved=fs_rd16(b+14), fats=b[16], fat=fs_rd16(b+22), roots=(fs_rd16(b+17)*32u+511u)/512u;
    uint32_t total=fs_rd16(b+19) ? fs_rd16(b+19) : fs_rd32(b+32);
    uint32_t clusters=(total-reserved-fats*fat-roots)/b[13], free=0;
    for (uint32_t c=2;c<clusters+2;c++) {
        if (c==2 || c*2/512!=(c-1)*2/512) OK(fake_raw_read(f,reserved+c*2/512,s));
        if (!fs_rd16(s+(c*2)%512)) free++;
    }
    return free;
}
/* Two lost clusters at the end of the volume, in both FAT copies. */
static void lost_chain(struct fake *f)
{
    uint8_t b[512], s[512]; OK(fake_raw_read(f,0,b));
    uint32_t reserved=fs_rd16(b+14), fat=fs_rd16(b+22), roots=(fs_rd16(b+17)*32u+511u)/512u;
    uint32_t total=fs_rd16(b+19) ? fs_rd16(b+19) : fs_rd32(b+32);
    uint32_t clusters=(total-reserved-2*fat-roots)/b[13];
    uint32_t a=clusters, c=clusters+1;
    for (unsigned copy=0;copy<2;copy++) {
        for (uint32_t k=0;k<2;k++) {
            uint32_t cl=k ? c : a, lba=reserved+copy*fat+cl*2/512;
            OK(fake_raw_read(f,lba,s)); CHECK(!fs_rd16(s+(cl*2)%512));
            fs_wr16(s+(cl*2)%512,(uint16_t)(k ? 0xffff : c)); OK(fake_raw_write(f,lba,s));
        }
    }
}
static int offline(struct storage *s,unsigned d,struct ciuki_scandisk *r)
{
    memset(r,0,sizeof(*r)); r->version=CIUKI_SCANDISK_VERSION; r->size=sizeof(*r); r->flags=CIUKI_SCANDISK_FIX;
    vfs_lock(&s->vfs,vfs_drive_mask(d));
    int e=storage_scandisk_offline_locked(s,d,r);
    vfs_unlock(&s->vfs);
    return e;
}
int main(int argc,char **argv)
{
    CHECK(argc==4);
    for (unsigned i=0;i<3;i++) OK(fake_open(&media[i],argv[i+1]));
    struct block_cache cache; struct fat_volume seed; struct fat_entry e;
    OK(cache_init(&cache,128*1024));
    OK(fat_mount(&seed,&cache,&media[0].dev,0,media[0].dev.capacity,true));
    OK(fat_create(&seed,0,"SYSTEM",FAT_ATTR_DIR,&e)); OK(fat_unmount(&seed)); cache_destroy(&cache);
    lost_chain(&media[2]);
    struct storage *s=storage_get(); disk_init(0); disk_init(2); OK(storage_setup(s,0));
    OK(storage_add_disk(s,0,&disks[0].dev)); OK(storage_add_disk(s,2,&disks[2].dev));
    OK(vfs_table_init(&s->vfs,&table,2));
    unsigned d=26;
    for (unsigned i=3;i<26;i++) { struct storage_volume *v=storage_volume(s,i); if (v && v->disk==2) { d=i; break; } }
    CHECK(d<26);
    OK(storage_enable_write(s,2)); OK(storage_enable_write(s,d));
    struct storage_volume *v=storage_volume(s,d); CHECK(v && !v->fat.readonly && s->vfs.volumes[d]==&v->fat);
    char path[32]; snprintf(path,sizeof(path),"%c:/DATA.BIN",'A'+d);
    int fd=vfs_open(&table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t done; OK(vfs_write(&table,fd,"payload",7,&done)); CHECK(done==7); OK(vfs_commit(&table,fd));
    struct ciuki_scandisk r;
    /* In use: the open file keeps the volume online (the caller schedules). */
    unsigned writes=media[2].writes;
    CHECK(offline(s,d,&r)==-FS_EBUSY && s->vfs.volumes[d]==&v->fat && !v->fat.readonly);
    CHECK(media[2].writes==writes);
    OK(vfs_close(&table,fd));
    /* A current folder on the drive is in use too (XP: "Cannot lock current drive"). */
    char folder[32]; snprintf(folder,sizeof(folder),"%c:/WORK",'A'+d); OK(vfs_mkdir(&table,folder,0));
    OK(vfs_chdir(&table,folder));
    CHECK(offline(s,d,&r)==-FS_EBUSY);
    snprintf(folder,sizeof(folder),"%c:/",'A'+d); OK(vfs_chdir(&table,folder));
    /* The system volume is never taken offline. */
    CHECK(offline(s,2,&r)==-FS_EINVAL && s->vfs.volumes[2]);
    /* Not in use: repaired now, published again under the same letter. */
    OK(offline(s,d,&r));
    CHECK((r.flags&CIUKI_SCANDISK_FIX) && (r.flags&CIUKI_SCANDISK_ERRORS) && (r.flags&CIUKI_SCANDISK_FIXED));
    CHECK(r.lost_chains==1 && r.lost_clusters==2 && r.salvaged_files==1 && !r.result);
    v=storage_volume(s,d); CHECK(v && s->vfs.volumes[d]==&v->fat && v->fat.mounted && !v->fat.readonly && !v->error);
    bool known=false; uint32_t free=fat_free_estimate(&v->fat,&known);
    CHECK(known && free==r.free_clusters);
    fd=vfs_open(&table,path,VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
    char got[8]; OK(vfs_read(&table,fd,got,sizeof(got),&done)); CHECK(done==7 && !memcmp(got,"payload",7));
    OK(vfs_close(&table,fd));
    fd=vfs_open(&table,path,VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0); OK(vfs_close(&table,fd));
    uint64_t bytes=0; uint32_t cb=0; OK(vfs_free_space(&table,d,&bytes,&cb)); CHECK(bytes==(uint64_t)free*cb && bytes);
    stop(s,true);
    CHECK(fat16_free(&media[2])==free);
    for (unsigned i=0;i<3;i++) fake_close(&media[i]);
    printf("PASS offline ScanDisk repair of %c: (in use refused, C: refused, lost chain saved, republished writable, free=%u exact)\n",'A'+d,free);
    return 0;
}
