/* fx-usbstick round 2, removable media through the production mount path
 * (mount.c, fat.c, fs_ro.c, the shared cache) with images made by the
 * upstream tools (tests/host/fs/removable_fixtures.py):
 *  - quick removal (storage.h STORAGE_QUIET_MS, Microsoft FastFAT's
 *    deferred-flush clean timer): a write to a removable FAT32, exFAT or
 *    NTFS stick, time advanced past the quiet period by the writer's pass
 *    (storage_quiet_service), then the stick is pulled (surprise removal):
 *    fsck.fat -n / fsck.exfat -n / ntfsfix -n on the image, the dirty
 *    indications read from the media, the file read back by a new mount; a
 *    pull inside the quiet period leaves the volume dirty; repeated writes
 *    postpone the clean; a write after a clean marks the volume in use
 *    again before it changes anything.
 *  - card readers (I2): a reader bound without a card publishes an empty
 *    removable letter (FS_ENXIO like an empty floppy drive), a card is
 *    mounted on that letter with a new mount generation
 *    (storage_removable_media_changed), its removal empties the letter
 *    again and expires handles of the old card as surprise removal does, a
 *    swap replaces the volume, unplugging or safely removing the reader
 *    takes the letter away.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/fs_ro.h>
#include "fake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The NTFS adapter's sync of removable media is ntfs_rw_sync_volume, which
 * clears the NTFS dirty flag as Linux v6.12 fs/ntfs3/super.c ntfs_sync_fs
 * does (ntfs_set_state NTFS_DIRTY_CLEAR): a quiet NTFS stick is clean. */
#ifndef NTFS_SYNC_CLEARS_DIRTY
#define NTFS_SYNC_CLEARS_DIRTY 1
#endif

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"REMOVABLE-R2 line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
struct ciuki_boot_info g_boot;
static struct vfs_table table;
static char last_quiet[256], last_media[256];
void klog(const char *fmt,...)
{
    char record[256]; va_list ap; va_start(ap,fmt); kvsnprintf(record,sizeof(record),fmt,ap); va_end(ap);
    if (strstr(record,"[storage] quick_removal")) snprintf(last_quiet,sizeof(last_quiet),"%s",record);
    if (strstr(record,"[usb-storage] media")) snprintf(last_media,sizeof(last_media),"%s",record);
    if (getenv("REMOVABLE_LOG")) fprintf(stderr,"%s\n",record);
}
void klog_periodic(const char *fmt,...) __attribute__((alias("klog")));
void klog_diag(const char *fmt,...) { (void)fmt; }

/* The clock the storage code reads (fs_port.h): the host's monotonic clock
 * plus a skip the test advances, so "time passes" without sleeping. */
static uint32_t skip_ms;
uint32_t fs_host_clock_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint32_t)((uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000)+__atomic_load_n(&skip_ms,__ATOMIC_RELAXED);
}
static void advance(uint32_t ms) { __atomic_add_fetch(&skip_ms,ms,__ATOMIC_RELAXED); }
static unsigned quiet(struct storage *s) { return storage_quiet_service(s,fs_now_ms()); }

static int sh(const char *fmt,...)
{
    char cmd[2048]; va_list ap; va_start(ap,fmt); vsnprintf(cmd,sizeof(cmd),fmt,ap); va_end(ap);
    int r=system(cmd); return r==-1 || !WIFEXITED(r) ? -1 : WEXITSTATUS(r);
}
static int letter_of(struct storage *s,struct blkdev *dev)
{
    for (unsigned d=3;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (v->present && v->removable && v->part.parent==dev) return (int)d;
    }
    return -1;
}
static void payload(char *buf,size_t n,unsigned seed)
{
    for (size_t i=0;i<n;i++) buf[i]=(char)('a'+(i*7+seed)%26);
    if (n) buf[n-1]='\n';
}
static void write_file(int d,const char *name,unsigned seed,size_t n)
{
    char path[48],buf[6000]; snprintf(path,sizeof(path),"%c:/%s",'A'+d,name); CHECK(n<=sizeof(buf));
    payload(buf,n,seed);
    int h=vfs_open(&table,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t done=0; OK(vfs_write(&table,h,buf,n,&done)); CHECK(done==n); OK(vfs_close(&table,h));
}
static void read_file(int d,const char *name,unsigned seed,size_t n)
{
    char path[48],want[6000],got[6000]; snprintf(path,sizeof(path),"%c:/%s",'A'+d,name);
    payload(want,n,seed);
    int h=vfs_open(&table,path,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t done=0; OK(vfs_read(&table,h,got,sizeof(got),&done)); OK(vfs_close(&table,h));
    CHECK(done==n && !memcmp(want,got,n));
}

/* ---- quick removal ---------------------------------------------------- */
enum quiet_fs { Q_FAT, Q_EXFAT, Q_NTFS };
static const char *const quiet_name[]={"fat32","exfat","ntfs"};
struct check { int fsck; bool dirty; };
/* The partition of the stick (LBA 2048) checked by the file system's own
 * tools; dirty: the medium's in-use indication (FAT32 FAT[1] ClnShutBitMask
 * cleared: fsck.fat "Dirty bit is set"; exFAT VolumeFlags bit 1; NTFS
 * $Volume flag 1 through ntfsinfo -f -m). */
static struct check inspect(const char *dir,const char *work,enum quiet_fs k)
{
    char part[512],log[512]; snprintf(part,sizeof(part),"%s/%s.part",dir,quiet_name[k]); snprintf(log,sizeof(log),"%s/%s.log",dir,quiet_name[k]);
    CHECK(!sh("dd if='%s' of='%s' bs=512 skip=2048 status=none",work,part));
    struct check c={0};
    if (k==Q_FAT) {
        c.fsck=sh("fsck.fat -n '%s' >'%s' 2>&1",part,log);
        c.dirty=!sh("grep -q 'Dirty bit is set' '%s'",log);
        /* fsck.fat 4.2 exits 1 for the dirty bit alone: any other finding fails. */
        if (c.fsck==1 && c.dirty && sh("grep -v -e 'Dirty bit' -e 'removing dirty bit' -e 'Leaving filesystem unchanged' "
                                         "-e '^fsck.fat' -e 'files,' -e '^ *$' '%s' | grep -q .",log)) c.fsck=0;
    } else if (k==Q_EXFAT) {
        c.fsck=sh("fsck.exfat -n '%s' >'%s' 2>&1",part,log);
        FILE *f=fopen(part,"rb"); CHECK(f); uint8_t b[2]; CHECK(!fseek(f,106,SEEK_SET) && fread(b,1,2,f)==2); fclose(f);
        c.dirty=(b[0]&2)!=0;
    } else {
        c.fsck=sh("ntfsfix -n '%s' >'%s' 2>&1",part,log);
        /* ntfsfix -n does not report the flag; ntfsinfo opens a dirty
         * volume only with -f and prints "Volume Flags: 0x0001 DIRTY". */
        c.dirty=!sh("ntfsinfo -f -m '%s' 2>/dev/null | grep 'Volume Flags:' | grep -q DIRTY",part);
        CHECK(!sh("ntfsinfo -f -m '%s' 2>/dev/null | grep -q 'Volume Flags:'",part));
    }
    if (c.fsck && getenv("REMOVABLE_LOG")) (void)sh("cat '%s' >&2",log);
    remove(part); remove(log);
    return c;
}
struct stick { struct storage *s; struct fake f; int d; };
static void stick_insert(struct stick *t,const char *work,uint32_t generation)
{
    t->s=storage_get(); OK(storage_setup(t->s,0)); OK(vfs_table_init(&t->s->vfs,&table,2));
    OK(fake_open(&t->f,work)); t->f.assert_io_unlocked=false; t->f.dev.media_generation=generation;
    OK(storage_add_removable(t->s,&t->f.dev)); (void)storage_activate_removable(t->s,&t->f.dev);
    t->d=letter_of(t->s,&t->f.dev); CHECK(t->d>=4);
    struct storage_volume *v=&t->s->volumes[t->d];
    CHECK(v->rofs ? v->rofs->ro.writable : !v->fat.readonly && v->fat.writable_session);
}
static void stick_pull(struct stick *t)
{
    OK(storage_remove_removable(t->s,&t->f.dev,true)); /* surprise: nothing more reaches the image */
    CHECK(letter_of(t->s,&t->f.dev)<0);
    vfs_table_destroy(&table); fake_close(&t->f); storage_destroy(t->s);
}
static const struct storage_volume *stick_volume(struct stick *t) { return &t->s->volumes[t->d]; }
/* The file is on the image: a fresh mount reads it back. */
static void stick_verify(const char *work,const char *name,unsigned seed,size_t n)
{
    struct stick t; t.s=storage_get(); OK(storage_setup(t.s,0)); OK(vfs_table_init(&t.s->vfs,&table,2));
    OK(fake_open(&t.f,work)); t.f.assert_io_unlocked=false; t.f.dev.media_generation=99;
    OK(storage_add_removable(t.s,&t.f.dev)); t.d=letter_of(t.s,&t.f.dev); CHECK(t.d>=4);
    read_file(t.d,name,seed,n);
    OK(storage_remove_removable(t.s,&t.f.dev,true)); vfs_table_destroy(&table); fake_close(&t.f); storage_destroy(t.s);
}
static void quick_removal(const char *dir,enum quiet_fs k)
{
    char fixture[512],work[512];
    snprintf(fixture,sizeof(fixture),"%s/quiet_%s.img",dir,quiet_name[k]);
    snprintf(work,sizeof(work),"%s/quiet_%s_work.img",dir,quiet_name[k]);
    bool ntfs_clean=k!=Q_NTFS || NTFS_SYNC_CLEARS_DIRTY;

    /* 1. Write, quiet period, pull: clean, data there. */
    CHECK(!sh("cp --sparse=always '%s' '%s'",fixture,work));
    struct stick t; stick_insert(&t,work,11);
    write_file(t.d,"QUIET.TXT",1,5000);
    CHECK(quiet(t.s)==1 && stick_volume(&t)->quiet_pending && !stick_volume(&t)->quiet_cleans); /* armed */
    advance(STORAGE_QUIET_MS-500); CHECK(quiet(t.s)==1 && !stick_volume(&t)->quiet_cleans);
    advance(600); CHECK(quiet(t.s)==0 && stick_volume(&t)->quiet_cleans==1 && !stick_volume(&t)->quiet_error);
    CHECK(strstr(last_quiet,"result=0") && strstr(last_quiet,k==Q_FAT ? "marked_clean=1" : "marked_clean=0"));
    advance(5000); CHECK(quiet(t.s)==0 && stick_volume(&t)->quiet_cleans==1); /* nothing changed: no I/O */
    unsigned writes=t.f.writes; advance(5000); (void)quiet(t.s); CHECK(t.f.writes==writes);
    stick_pull(&t);
    struct check c=inspect(dir,work,k);
    CHECK(!c.fsck && c.dirty==!ntfs_clean);
    stick_verify(work,"QUIET.TXT",1,5000);
    CHECK(!inspect(dir,work,k).fsck);

    /* 2. A pull inside the quiet period finds the stick in use (expected). */
    CHECK(!sh("cp --sparse=always '%s' '%s'",fixture,work));
    stick_insert(&t,work,12);
    write_file(t.d,"EARLY.TXT",2,3000);
    CHECK(quiet(t.s)==1); advance(STORAGE_QUIET_MS-700); CHECK(quiet(t.s)==1 && !stick_volume(&t)->quiet_cleans);
    stick_pull(&t);
    c=inspect(dir,work,k); CHECK(c.dirty);

    /* 3. Repeated writes postpone the clean; 4. the next write after a
     * clean marks the volume in use again before changing it. */
    CHECK(!sh("cp --sparse=always '%s' '%s'",fixture,work));
    stick_insert(&t,work,13);
    write_file(t.d,"ONE.TXT",3,2000); CHECK(quiet(t.s)==1);
    for (unsigned i=0;i<4;i++) {
        advance(STORAGE_QUIET_MS-400);
        write_file(t.d,"ONE.TXT",4+i,2000+i);
        CHECK(quiet(t.s)==1 && !stick_volume(&t)->quiet_cleans); /* re-armed */
    }
    advance(STORAGE_QUIET_MS-400); CHECK(quiet(t.s)==1 && !stick_volume(&t)->quiet_cleans);
    advance(500); CHECK(quiet(t.s)==0 && stick_volume(&t)->quiet_cleans==1);
    write_file(t.d,"TWO.TXT",9,1000); /* in use again first (FAT: fat.c quiet_redirty) */
    stick_pull(&t);
    c=inspect(dir,work,k); CHECK(c.dirty);
    CHECK(!c.fsck); /* fsck.fat's exit 1 for the dirty bit alone is filtered by inspect() */
    stick_verify(work,"ONE.TXT",7,2003);
    remove(work);
    printf("PASS fx-usbstick quick removal %s: clean %u ms after the last write (fsck clean%s, data read back), "
           "dirty when pulled within the quiet period, postponed by repeated writes, in use again on the next write\n",
           quiet_name[k],STORAGE_QUIET_MS,ntfs_clean ? "" : ", NTFS dirty flag kept until ntfs_rw_sync clears it");
}

/* ---- card reader (I2) ------------------------------------------------- */
struct reader { struct blkdev dev; struct fake *card; };
static int reader_read(struct blkdev *d,uint64_t lba,uint32_t n,void *b)
{ struct reader *r=d->ctx; int e=blkdev_range(d,lba,n); return e ? e : r->card ? r->card->dev.read(&r->card->dev,lba,n,b) : -FS_EIO; }
static int reader_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *b)
{ struct reader *r=d->ctx; int e=blkdev_range(d,lba,n); return e ? e : r->card ? r->card->dev.write(&r->card->dev,lba,n,b) : -FS_EIO; }
static int reader_flush(struct blkdev *d)
{ struct reader *r=d->ctx; return r->card ? r->card->dev.flush(&r->card->dev) : -FS_EIO; }
/* As the driver does before calling storage_removable_media_changed (I2):
 * capacity and a new media generation for the card now in the slot. */
static void reader_card(struct reader *r,struct fake *card)
{
    r->card=card; r->dev.capacity=card ? card->dev.capacity : 0; r->dev.media_generation++;
}
static void card_reader(const char *dir)
{
    char path[512];
    struct fake fat,other,exf; bool have_exfat=false;
    snprintf(path,sizeof(path),"%s/card_fat16.img",dir); OK(fake_open(&fat,path)); fat.assert_io_unlocked=false;
    snprintf(path,sizeof(path),"%s/gpt.img",dir); OK(fake_open(&other,path)); other.assert_io_unlocked=false;
#ifdef FX_EXFAT
    snprintf(path,sizeof(path),"%s/exfat_whole.img",dir); OK(fake_open(&exf,path)); exf.assert_io_unlocked=false; have_exfat=true;
#else
    memset(&exf,0,sizeof(exf));
#endif
    struct storage *s=storage_get(); OK(storage_setup(s,0)); OK(vfs_table_init(&s->vfs,&table,2));
    struct reader r={.dev={.read=reader_read,.write=reader_write,.flush=reader_flush,.sector_size=512,
        .write_cache_state=BLKDEV_CACHE_ENABLED,.media_generation=1}};
    r.dev.ctx=&r;
    /* Bound without a card: E: is a removable drive with no media. */
    OK(storage_add_removable(s,&r.dev));
    CHECK(vfs_drive_slot(&s->vfs,4)==VFS_SLOT_REMOVABLE && !vfs_drive_present(&s->vfs,4) && vfs_letter_taken(&s->vfs,4));
    vfs_lock(&s->vfs,0); CHECK(storage_removable_empty_locked(s,4)==&r.dev && !storage_removable_empty_locked(s,5)); vfs_unlock(&s->vfs);
    CHECK(s->volumes[4].no_media && !s->volumes[4].present && s->volumes[4].removable);
    CHECK(storage_add_removable(s,&r.dev)==-FS_EBUSY); /* published once */
    /* Not ready, as an empty floppy drive (fx-emptydrive); unknown letters stay ENOENT. */
    CHECK(vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO);
    CHECK(vfs_open(&table,"E:/NEW.TXT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0)==-FS_ENXIO);
    CHECK(vfs_mkdir(&table,"E:/DIR",0)==-FS_ENXIO);
    struct fat_entry st; CHECK(vfs_stat(&table,"E:/",&st)==-FS_ENXIO);
    CHECK(vfs_open(&table,"G:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
    /* A stick plugged in meanwhile never takes the reader's letter. */
    other.dev.media_generation=50; OK(storage_add_removable(s,&other.dev)); CHECK(letter_of(s,&other.dev)==5);
    OK(storage_remove_removable(s,&other.dev,false));

    /* Card in: mounted on E: with a new mount generation, writable. */
    uint32_t generation=s->vfs.generation[4];
    reader_card(&r,&fat); OK(storage_removable_media_changed(s,&r.dev,0,0,0));
    CHECK(letter_of(s,&r.dev)==4 && s->vfs.volumes[4]==&s->volumes[4].fat && !s->volumes[4].no_media);
    CHECK(s->vfs.generation[4]!=generation && (s->vfs.drive_flags[4]&VFS_DRIVE_REMOVABLE) && strstr(last_media,"state=mounted"));
    CHECK(vfs_drive_slot(&s->vfs,4)==VFS_SLOT_REMOVABLE && !s->volumes[4].fat.readonly);
    vfs_lock(&s->vfs,0); CHECK(!storage_removable_empty_locked(s,4)); vfs_unlock(&s->vfs);
    int h=vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    char text[64]; size_t done=0; OK(vfs_read(&table,h,text,sizeof(text),&done)); CHECK(done>0 && !memcmp(text,"hello",5));
    /* Card out with the file still open: the handle expires as by surprise
     * removal, E: is empty again and the reader stays bound. */
    unsigned writes=fat.writes;
    reader_card(&r,0); OK(storage_removable_media_changed(s,&r.dev,0,0,0));
    CHECK(fat.writes==writes && strstr(last_media,"state=no_media")); /* nothing written after the card left */
    CHECK(!vfs_drive_present(&s->vfs,4) && vfs_drive_slot(&s->vfs,4)==VFS_SLOT_REMOVABLE && s->volumes[4].no_media && !r.dev.quarantined);
    CHECK(vfs_read(&table,h,text,sizeof(text),&done)<0); OK(vfs_close(&table,h));
    CHECK(vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO);
    vfs_lock(&s->vfs,0); CHECK(storage_removable_empty_locked(s,4)==&r.dev); vfs_unlock(&s->vfs);
    /* The same card again, then an exFAT card swapped in directly. */
    reader_card(&r,&fat); OK(storage_removable_media_changed(s,&r.dev,0,0,0));
    CHECK(letter_of(s,&r.dev)==4); h=vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    if (have_exfat) {
        reader_card(&r,&exf); OK(storage_removable_media_changed(s,&r.dev,0,0,0));
        CHECK(vfs_read(&table,h,text,sizeof(text),&done)<0); OK(vfs_close(&table,h));
        CHECK(letter_of(s,&r.dev)==4 && s->volumes[4].rofs && s->vfs.ro_volumes[4]==&s->volumes[4].rofs->ro && !s->vfs.volumes[4]);
        CHECK(vfs_stat(&table,"E:/",&st)==0);
        reader_card(&r,0); OK(storage_removable_media_changed(s,&r.dev,0,0,0));
        CHECK(!vfs_drive_present(&s->vfs,4) && s->volumes[4].no_media && !s->volumes[4].rofs);
        for (unsigned i=0;i<STORAGE_NTFS;i++) CHECK(!s->ntfs[i].present);
        reader_card(&r,&fat); OK(storage_removable_media_changed(s,&r.dev,0,0,0)); CHECK(letter_of(s,&r.dev)==4);
    } else OK(vfs_close(&table,h));
    /* Unplugged with a card in: letter gone (not "not ready"). */
    OK(storage_remove_removable(s,&r.dev,true));
    CHECK(!vfs_drive_slot(&s->vfs,4) && !vfs_drive_present(&s->vfs,4) && !s->volumes[4].no_media);
    CHECK(vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
    /* A second reader, empty, safely removed: its letter goes as well
     * (letters are never reused: G:). */
    struct reader r2={.dev={.read=reader_read,.write=reader_write,.flush=reader_flush,.sector_size=512,
        .write_cache_state=BLKDEV_CACHE_ENABLED,.media_generation=70}};
    r2.dev.ctx=&r2;
    OK(storage_add_removable(s,&r2.dev)); CHECK(vfs_drive_slot(&s->vfs,6)==VFS_SLOT_REMOVABLE && s->volumes[6].no_media);
    OK(storage_remove_removable(s,&r2.dev,false));
    CHECK(!vfs_drive_slot(&s->vfs,6) && s->volumes[6].safely_removed && !s->volumes[6].no_media);
    vfs_table_destroy(&table); storage_destroy(s);
    fake_close(&fat); fake_close(&other); if (have_exfat) fake_close(&exf);
    printf("PASS fx-usbstick card reader: empty letter published (ENXIO as an empty floppy), stick takes the next letter, "
           "card in/out/swap on the same letter with new mount generations%s, open handles expire, unplug and safe removal take the letter\n",
           have_exfat ? " (FAT16 and exFAT cards)" : "");
}
int main(int argc,char **argv)
{
    CHECK(argc==2);
    setvbuf(stdout,0,_IOLBF,0);
    const char *dir=argv[1];
    card_reader(dir);
    quick_removal(dir,Q_FAT);
#ifdef FX_EXFAT
    quick_removal(dir,Q_EXFAT);
#endif
    quick_removal(dir,Q_NTFS);
    printf("PASS fx-usbstick removable round 2 (%u checks)\n",checks);
    return 0;
}
