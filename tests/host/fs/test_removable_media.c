/* fx-usbstick: removable media through the production mount path
 * (storage_add_removable / storage_remove_removable, partition.c, VFS,
 * shared cache) with images made by the upstream tools
 * (tests/host/fs/removable_fixtures.py): a GPT stick (EFI System Partition
 * not lettered, Basic Data FAT32 mounted), the same with a destroyed primary
 * GPT header (alternate header), an MBR partition above LBA28 (a 140 GiB
 * sparse stick), an NTFS stick, and exFAT sticks (MBR and superfloppy) when
 * the ported exFAT driver is linked (-DFX_EXFAT). Each medium is removed
 * once safely and once by surprise.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/fs_ro.h>
#include "fake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"REMOVABLE line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
struct ciuki_boot_info g_boot;
static struct vfs_table table;
static const char hello[]="hello from a removable medium\n";
static char last_volume[256];
void klog(const char *fmt,...)
{
    char record[256]; va_list ap; va_start(ap,fmt); kvsnprintf(record,sizeof(record),fmt,ap); va_end(ap);
    if (strstr(record,"[usb-storage] volume")) snprintf(last_volume,sizeof(last_volume),"%s",record);
    if (getenv("REMOVABLE_LOG")) fprintf(stderr,"%s\n",record);
}
void klog_periodic(const char *fmt,...) __attribute__((alias("klog")));
void klog_diag(const char *fmt,...) { (void)fmt; }

static int letter_of(struct storage *s,struct blkdev *dev)
{
    for (unsigned d=3;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (v->present && v->removable && v->part.parent==dev) return (int)d;
    }
    return -1;
}
static unsigned letters_of(struct storage *s,struct blkdev *dev)
{
    unsigned n=0;
    for (unsigned d=3;d<26;d++) if (s->volumes[d].present && s->volumes[d].removable && s->volumes[d].part.parent==dev) n++;
    return n;
}
static void read_hello(int d,const char *name)
{
    char path[32]; snprintf(path,sizeof(path),"%c:/%s",'A'+d,name);
    int h=vfs_open(&table,path,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    char text[64]={0}; size_t n=0; OK(vfs_read(&table,h,text,sizeof(text),&n));
    CHECK(n==sizeof(hello)-1 && !memcmp(text,hello,n)); OK(vfs_close(&table,h));
}
/* kind: expected file system name in the mount record; file: NULL when the
 * medium carries no test file (exFAT made by mkfs.exfat only). */
static void medium(const char *path,const char *fs,const char *file,bool expect_rw)
{
    struct storage *s=storage_get();
    OK(storage_setup(s,0)); OK(vfs_table_init(&s->vfs,&table,2));
    for (unsigned round=0;round<2;round++) {
        struct fake f; OK(fake_open(&f,path));
        f.assert_io_unlocked=false;
        f.dev.media_generation=100+round;
        last_volume[0]=0;
        OK(storage_add_removable(s,&f.dev));
        int d=letter_of(s,&f.dev); CHECK(d>=3 && letters_of(s,&f.dev)==1);
        CHECK(s->vfs.drive_flags[d]&VFS_DRIVE_REMOVABLE);
        struct storage_volume *v=&s->volumes[d];
        if (strcmp(fs,"fat")) {
            CHECK(v->rofs && s->vfs.ro_volumes[d]==&v->rofs->ro && !s->vfs.volumes[d] && strstr(last_volume,fs));
            CHECK(v->rofs->ro.writable==expect_rw);
        } else CHECK(!v->rofs && s->vfs.volumes[d]==&v->fat);
        if (file) read_hello(d,file);
        struct fat_entry st; char root_path[8]; snprintf(root_path,sizeof(root_path),"%c:/",(char)('A'+d)); (void)vfs_stat(&table,root_path,&st);
        if (round==0) {
            /* An open file refuses the safe removal; closing it allows it. */
            int h=-1;
            if (file) { char p2[32]; snprintf(p2,sizeof(p2),"%c:/%s",'A'+d,file); h=vfs_open(&table,p2,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
                CHECK(storage_remove_removable(s,&f.dev,false)==-FS_EBUSY && letter_of(s,&f.dev)==d); OK(vfs_close(&table,h)); }
            OK(storage_remove_removable(s,&f.dev,false));
            CHECK(letter_of(s,&f.dev)<0 && !s->vfs.ro_volumes[d] && !s->vfs.volumes[d]);
            CHECK(!v->rofs && v->safely_removed);
        } else {
            OK(storage_remove_removable(s,&f.dev,true));
            CHECK(letter_of(s,&f.dev)<0 && !s->vfs.ro_volumes[d] && !s->vfs.volumes[d] && !v->rofs);
            char p3[8]; snprintf(p3,sizeof(p3),"%c:/",'A'+d); CHECK(vfs_stat(&table,p3,&st)<0);
        }
        for (unsigned i=0;i<STORAGE_NTFS;i++) CHECK(!s->ntfs[i].present); /* slots returned */
        fake_close(&f);
    }
    vfs_table_destroy(&table); storage_destroy(s);
    printf("PASS fx-usbstick removable %s: %s mounted with one letter, %s, safe removal (open file refused) and surprise removal\n",
           path,fs,file ? "file read" : "root listed");
}
static void partition_tables(const char *dir)
{
    char path[512]; struct fake f; struct partition_table t;
    snprintf(path,sizeof(path),"%s/gpt.img",dir); OK(fake_open(&f,path));
    CHECK(partition_scan(&f.dev,&t)==-FS_EOPNOTSUPP); /* fixed disks: unchanged */
    OK(partition_scan_removable(&f.dev,&t));
    CHECK(t.count==2 && t.entries[0].gpt && !t.entries[0].basic_data && t.entries[1].gpt && t.entries[1].basic_data);
    CHECK(t.entries[0].start==2048 && t.entries[0].count==32768);
    /* A corrupted entry array (CRC32) is refused in the primary; the
     * alternate (its own copy) still validates. */
    uint8_t b[512]; OK(fake_raw_read(&f,2,b)); b[40]^=1; OK(fake_raw_write(&f,2,b));
    OK(partition_scan_removable(&f.dev,&t)); CHECK(t.count==2);
    b[40]^=1; OK(fake_raw_write(&f,2,b)); fake_close(&f);
    snprintf(path,sizeof(path),"%s/gpt_backup.img",dir); OK(fake_open(&f,path));
    OK(partition_scan_removable(&f.dev,&t)); CHECK(t.count==2 && t.entries[1].basic_data);
    fake_close(&f);
    snprintf(path,sizeof(path),"%s/mbr_big.img",dir); OK(fake_open(&f,path));
    CHECK(partition_scan(&f.dev,&t)==-FS_EINVAL); /* fixed disks keep LBA28 */
    OK(partition_scan_removable(&f.dev,&t)); CHECK(t.count==1 && t.entries[0].start==(1u<<28)+2048 && t.entries[0].type==0x0c);
    fake_close(&f);
    puts("PASS fx-usbstick partition tables: GPT primary/alternate with CRC32 checks, Basic Data vs EFI System, MBR above LBA28 on removable media only");
}
int main(int argc,char **argv)
{
    CHECK(argc==2);
    const char *dir=argv[1]; char path[512];
    partition_tables(dir);
    snprintf(path,sizeof(path),"%s/gpt.img",dir); medium(path,"fat","HELLO.TXT",true);
    snprintf(path,sizeof(path),"%s/gpt_backup.img",dir); medium(path,"fat","HELLO.TXT",true);
    snprintf(path,sizeof(path),"%s/mbr_big.img",dir); medium(path,"fat","HELLO.TXT",true);
    snprintf(path,sizeof(path),"%s/ntfs.img",dir); medium(path,"ntfs","HELLO.TXT",true);
#ifdef FX_EXFAT
    snprintf(path,sizeof(path),"%s/exfat.img",dir); medium(path,"exfat",NULL,true);
    snprintf(path,sizeof(path),"%s/exfat_whole.img",dir); medium(path,"exfat",NULL,true);
#else
    /* Without the driver an exFAT stick gets no letter (and no error). */
    struct storage *s=storage_get(); OK(storage_setup(s,0));
    struct fake f; snprintf(path,sizeof(path),"%s/exfat.img",dir); OK(fake_open(&f,path)); f.assert_io_unlocked=false;
    CHECK(storage_add_removable(s,&f.dev)==-FS_ENOENT && letter_of(s,&f.dev)<0);
    fake_close(&f); storage_destroy(s);
    puts("PASS fx-usbstick exFAT stick without the driver: no letter");
#endif
    printf("PASS fx-usbstick removable media (%u checks)\n",checks);
    return 0;
}
