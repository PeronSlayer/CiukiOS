/* fx-usbstick round 2: end to end through usb_storage.c and the REAL
 * storage layer (mount.c, partition.c, fat.c, fs_ro.c, vfs.c, blkpart.c,
 * ntfs_fs.c/ntfs_ro.c and the Linux exFAT port), no --wrap and no
 * stand-in, over the storage_test.c BOT device model and the worker path
 * (usb_storage_service, usb_storage_media_poll, usb_storage_eject):
 * a. a card reader without a card: empty letter, "not ready";
 * b. a FAT16 card (mkfs.fat + mcopy) inserted: mounted on the same letter;
 * c. swapped for an exFAT card (mkfs.exfat): the old volume retired, the
 *    new one mounted on the same letter, a file written and read back;
 * d. card out: the empty letter again, usb_storage_media_poll -FS_ENXIO;
 * e. Safely Remove of the empty reader;
 * f. a 4 KiB-logical-block disk (READ CAPACITY block length 4096) with a
 *    GPT (sfdisk --sector-size 4096) and an exFAT partition (mkfs.exfat -s
 *    4096): bound, mounted, a file written across partial 4 KiB blocks and
 *    read back, Safely Removed; storage_run.sh then runs fsck.exfat -n on
 *    the partition extracted from the device image.
 * Images are made by storage_run.sh under build/host/usb-e2e/.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "storage_test.c"
#undef main

static const char *dir;
static char image_path[512];
static const char *image(const char *name)
{ snprintf(image_path,sizeof(image_path),"%s/%s",dir,name); return image_path; }
/* The model's medium becomes another image (shared: writes reach the file). */
static void insert_image(const char *name, bool shared)
{
    int fd=open(image(name),shared ? O_RDWR : O_RDONLY);assert(fd>=0);
    struct stat st;assert(!fstat(fd,&st));
    uint8_t *p=mmap(NULL,(size_t)st.st_size,PROT_READ|PROT_WRITE,shared ? MAP_SHARED : MAP_PRIVATE,fd,0);
    assert(p!=MAP_FAILED);close(fd);
    assert(!munmap(m.image,m.bytes));m.image=p;m.bytes=(size_t)st.st_size;
}
static void read_back(struct vfs_table *t, const char *path, const void *expect, size_t bytes)
{
    int h=vfs_open(t,path,VFS_READ,VFS_DENY_NONE,0);assert(h>=0);
    uint8_t *got=malloc(bytes+16);assert(got);size_t done=0;
    assert(!vfs_read(t,h,got,bytes+16,&done) && done==bytes && !memcmp(got,expect,bytes));
    assert(!vfs_close(t,h));free(got);
}
static void write_file(struct vfs_table *t, const char *path, const void *data, size_t bytes)
{
    int h=vfs_open(t,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    if(h<0) fprintf(stderr,"usb e2e: open %s for writing: %d\n",path,h);
    assert(h>=0);size_t done=0;
    assert(!vfs_write(t,h,data,bytes,&done) && done==bytes && !vfs_commit(t,h) && !vfs_close(t,h));
}
/* Pointer to `needle` in the records written since `from`, after `after`. */
static const char *record_after(size_t from, const char *after, const char *needle)
{
    const char *p=strstr(records+from,needle);
    return p && (!after || p>after) ? p : NULL;
}
static void card_reader(void)
{
    static const char hello[]="hello from the card\n";
    /* a. A reader without a card binds and gets its letter, not ready. */
    setup(image("card16.img"),false);m.no_medium=true;attach();usb_storage_service(&m.h);
    struct storage *st=storage_get();struct usb_storage *s=&device()->storage;
    assert(s->published && s->online && !s->medium_present && !block()->capacity);
    assert(!st->volumes[4].present && st->volumes[4].no_media && vfs_drive_slot(&st->vfs,4)==VFS_SLOT_REMOVABLE);
    vfs_lock(&st->vfs,0);assert(storage_removable_empty_locked(st,4)==block());vfs_unlock(&st->vfs);
    struct vfs_table *t=calloc(1,sizeof(*t));assert(t && !vfs_table_init(&st->vfs,t,2));
    struct fat_entry entry;
    assert(vfs_open(t,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO && vfs_stat(t,"E:/",&entry)==-FS_ENXIO);
    /* b. The FAT16 card in (UNIT ATTENTION 28h, then ready): the worker's
     * check, the real storage_removable_media_changed, the same letter. */
    uint32_t mount_generation=st->vfs.generation[4],generation=block()->media_generation;
    m.no_medium=false;m.ua=true;m.now+=2000;usb_storage_service(&m.h);
    assert(block()->capacity==m.bytes/512 && block()->media_generation!=generation && !s->media_changed);
    assert(st->vfs.volumes[4]==&st->volumes[4].fat && !st->volumes[4].no_media && st->vfs.generation[4]!=mount_generation);
    assert(strstr(records,"[usb-storage] media drive=E sectors=") && strstr(records,"state=mounted result=0"));
    read_back(t,"E:/HELLO.TXT",hello,sizeof(hello)-1);
    /* c. Swapped for an exFAT card: retired first (capacity 0, the empty
     * letter), then mounted on E: (two calls, in this order). */
    insert_image("cardex.img",false);m.ua=true;generation=block()->media_generation;
    size_t from=records_at;m.now+=1000;usb_storage_service(&m.h);
    const char *retired=record_after(from,NULL,"state=no_media result=0");
    const char *mounted=record_after(from,retired,"state=mounted result=0");
    assert(retired && mounted && record_after(from,NULL,"[usb-storage] media_retired addr=1"));
    assert(block()->capacity==m.bytes/512 && block()->media_generation!=generation);
    assert(st->volumes[4].rofs && st->vfs.ro_volumes[4]==&st->volumes[4].rofs->ro && !st->vfs.volumes[4] && !st->volumes[4].no_media);
    assert(!vfs_stat(t,"E:/",&entry));
    static const char note[]="written to the exFAT card through the USB reader\n";
    write_file(t,"E:/NOTE.TXT",note,sizeof(note)-1);read_back(t,"E:/NOTE.TXT",note,sizeof(note)-1);
    /* d. Card out: the empty letter again. */
    m.no_medium=true;m.now+=1000;usb_storage_service(&m.h);
    assert(!block()->capacity && !s->medium_present && !vfs_drive_present(&st->vfs,4));
    assert(st->volumes[4].no_media && !st->volumes[4].rofs && vfs_drive_slot(&st->vfs,4)==VFS_SLOT_REMOVABLE);
    assert(vfs_open(t,"E:/NOTE.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO);
    assert(usb_storage_media_poll(block(),1000)==-FS_ENXIO);
    /* e. Safely Remove of the empty reader: the letter goes, the device stops. */
    unsigned commands=m.commands;
    assert(usb_storage_eject(st,4,block()->media_generation+1)==-FS_EIO && s->online);
    assert(!usb_storage_eject(st,4,block()->media_generation));
    assert(s->ejected && !s->online && !s->published && block()->quarantined && m.commands==commands);
    assert(!vfs_drive_slot(&st->vfs,4) && !st->volumes[4].no_media && st->volumes[4].safely_removed);
    assert(vfs_open(t,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
    m.now+=5000;usb_storage_service(&m.h);assert(m.commands==commands);
    vfs_table_destroy(t);free(t);cleanup();
    puts("PASS fx-usbstick round 2 end to end (real mount.c): empty reader letter not ready, FAT16 card mounted on E: with a new generation, exFAT card swapped in (retired, then mounted on E:, file written and read), card out (empty E:, media poll ENXIO), Safely Remove of the empty reader");
}
static void disk4k(void)
{
    /* f. A 4 KiB-logical-block disk, GPT + exFAT -s 4096. */
    setup(image("card16.img"),false);insert_image("disk4k.img",true);m.sector_size=4096;
    attach();usb_storage_service(&m.h);
    struct storage *st=storage_get();struct usb_storage *s=&device()->storage;
    assert(s->published && block()->logical_block_size==4096 && block()->capacity==m.bytes/512);
    assert(st->volumes[4].rofs && st->vfs.ro_volumes[4]==&st->volumes[4].rofs->ro && st->volumes[4].partition==1);
    struct vfs_table *t=calloc(1,sizeof(*t));assert(t && !vfs_table_init(&st->vfs,t,4));
    /* 10,000 bytes: two whole 4 KiB clusters and a partial third; then
     * 3,000 bytes rewritten at offset 2,500, inside and across blocks. */
    size_t bytes=10000;uint8_t *data=malloc(bytes);assert(data);
    for(size_t i=0;i<bytes;i++) data[i]=(uint8_t)(i*7u+3u);
    unsigned writes=m.writes;
    write_file(t,"E:/DATA.BIN",data,bytes);
    int h=vfs_open(t,"E:/DATA.BIN",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);assert(h>=0);
    uint64_t position;size_t done;assert(!vfs_seek(t,h,2500,VFS_SEEK_SET,&position) && position==2500);
    for(size_t i=2500;i<5500;i++) data[i]=(uint8_t)~data[i];
    assert(!vfs_write(t,h,data+2500,3000,&done) && done==3000 && !vfs_commit(t,h) && !vfs_close(t,h));
    read_back(t,"E:/DATA.BIN",data,bytes);
    assert(m.writes>writes);
    /* Safely Remove: exFAT synchronized (VolumeDirty cleared), cache flushed. */
    vfs_table_destroy(t);free(t);
    assert(!usb_storage_eject(st,4,block()->media_generation) && s->ejected);
    assert(!msync(m.image,m.bytes,MS_SYNC));
    printf("PASS fx-usbstick round 2 end to end 4 KiB disk: READ CAPACITY block 4096, GPT in 4 KiB LBAs, exFAT (-s 4096) mounted through mount.c, %zu bytes written and rewritten across partial blocks, read back, safely removed (WRITE commands=%u)\n",
           bytes,m.writes-writes);
    free(data);cleanup();
}
int main(int argc,char **argv)
{
    assert(argc==2);dir=argv[1];
    setvbuf(stdout,NULL,_IOLBF,0);
    card_reader();disk4k();
    puts("PASS USB storage end-to-end suite (ASan/UBSan)");
    return 0;
}
