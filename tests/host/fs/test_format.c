/* G29 production formatter and removable mount path, file-backed media.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdlib.h>
#include <string.h>
#include <ciuki/storage.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include "fake.h"
#include "scan.h"
#include <stdarg.h>
#include <stdio.h>

#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FORMAT line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) do { int result=(x); checks++; if (result) { fprintf(stderr,"FORMAT line %d: %s => %d\n",__LINE__,#x,result); exit(1); } } while (0)
static unsigned checks;
static unsigned formatted_tracks;
static struct fake media;
static struct storage *observed_storage;
static unsigned observed_drive, observed_guards;
static bool replace_medium, guard_checked;
static unsigned cancel_phase, cancel_seen, progress_seen, commit_refused;
static bool cancel_invalidation_error;
struct ciuki_boot_info g_boot;
void klog(const char *fmt, ...) { (void)fmt; }
void fs_host_service(void)
{
    struct storage *s=observed_storage;
    if (!s) return;
    struct storage_volume *v=&s->volumes[observed_drive];
    if (!v->formatting || v->present) return;
    if (s->vfs.active) return; /* namespace-held error cleanup is not a raw yield point */
    uint32_t state=__atomic_load_n(&v->format_state,__ATOMIC_ACQUIRE);
    if (state!=CIUKI_FORMAT_RUNNING && state!=CIUKI_FORMAT_COMMITTING) return;
    /* This hook runs on the formatter's task, also inside the later FAT
     * mount/census volume lock. Observe raw-format yield points only; an
     * actual status caller is a separate task with no filesystem locks. */
    if (__atomic_load_n(&v->format_phase,__ATOMIC_ACQUIRE)==CIUKI_FORMAT_PHASE_COMMIT &&
        __atomic_load_n(&v->format_completed,__ATOMIC_ACQUIRE)) return;
    struct ciuki_media_format_status status={.version=CIUKI_MEDIA_VERSION,.size=sizeof(status),.drive=observed_drive,.generation=media.dev.media_generation};
    unsigned reads=media.reads,writes=media.writes;
    OK(storage_format_status(s,&status,false));
    CHECK(status.completed<=status.total && media.reads==reads && media.writes==writes);
    if (status.completed) progress_seen++;
    if (status.state==CIUKI_FORMAT_COMMITTING) {
        CHECK(storage_format_status(s,&status,true)==-FS_EBUSY); commit_refused++;
    }
    if (cancel_phase && status.phase==cancel_phase && status.completed && !cancel_seen) {
        OK(storage_format_status(s,&status,true)); CHECK(status.state==CIUKI_FORMAT_CANCEL_REQUESTED);
        OK(storage_format_status(s,&status,true)); cancel_seen++;
        if (cancel_invalidation_error) media.fail_write_call=media.writes+1;
    }
    if (guard_checked) return;
    guard_checked=true;
    CHECK(s->vfs.mutating&vfs_drive_mask(observed_drive));
    CHECK(!s->vfs.volumes[observed_drive]); observed_guards++;
    /* A concurrent insertion/retry cannot reuse the retained raw view. */
    if (observed_drive<2) CHECK(storage_add_floppy(s,&media.dev,observed_drive)==-FS_EBUSY);
    else CHECK(storage_add_removable(s,&media.dev)==-FS_EBUSY);
    if (replace_medium) { media.dev.media_generation++; replace_medium=false; }
}
int floppy_format_track(struct blkdev *dev,unsigned cylinder,unsigned head)
{
    CHECK(dev==&media.dev && cylinder<80 && head<2);
    uint8_t fill[512]; memset(fill,0xf6,sizeof(fill)); formatted_tracks++;
    uint32_t lba=(cylinder*2+head)*18;
    for (unsigned sector=0;sector<18;sector++) { int e=dev->write(dev,lba+sector,1,fill); if(e)return e; }
    return 0;
}
static struct ciuki_media_format request(unsigned drive)
{
    return (struct ciuki_media_format){.version=CIUKI_MEDIA_VERSION,.size=sizeof(struct ciuki_media_format),
        .drive=drive,.generation=media.dev.media_generation};
}
static struct storage *start(unsigned drive)
{
    struct storage *s=storage_get();
    OK(storage_setup(s,0));
    if (drive<2) OK(storage_add_floppy(s,&media.dev,drive));
    else OK(storage_add_removable(s,&media.dev));
    CHECK(s->vfs.volumes[drive]);
    return s;
}
/* fx-sshchk: FORMAT's serial from the date and time (2026-11-21 16:45:30.27). */
static bool fixed_clock(uint16_t *date, uint16_t *time, uint8_t *tenths)
{ *date=(uint16_t)((46u<<9)|(11u<<5)|21u); *time=(uint16_t)((16u<<11)|(45u<<5)|15u); *tenths=27; return true; }
#define FORMAT_SERIAL 0x18172930u /* (11<<8|21)+(30<<8|27), (16<<8|45)+2026 */
static void stop(struct storage *s)
{
    storage_destroy(s);
    fake_reset(&media);
}
static void success(unsigned family, unsigned drive, bool quick)
{
    struct storage *s=start(drive);
    struct ciuki_media_format r=request(drive);
    unsigned writes=media.writes;
    OK(storage_format_removable(s,&r,false));
    CHECK(media.writes==writes && r.sectors==media.dev.capacity && r.filesystem==family && r.supported_filesystems);
    r.filesystem=family; r.flags=quick ? CIUKI_FORMAT_QUICK : 0;
    memcpy(r.label,"test label",11);
    unsigned reads=media.reads;
    uint32_t previous=s->vfs.generation[drive];
    observed_storage=s; observed_drive=drive; guard_checked=false; unsigned guards=observed_guards;
    OK(storage_format_removable(s,&r,true));
    observed_storage=0; CHECK(observed_guards>guards && !s->volumes[drive].formatting);
    CHECK(s->volumes[drive].present && !s->volumes[drive].fat.readonly);
    CHECK(s->vfs.generation[drive]>previous && s->volumes[drive].fat.type==family);
    CHECK(!strcmp(r.label,"TEST LABEL") && r.cluster_bytes);
    if (!quick) CHECK(media.reads-reads>=media.dev.capacity);
    else CHECK(media.reads-reads<media.dev.capacity);
    uint8_t boot[512], root[512], mirror[512], first[512];
    OK(fake_raw_read(&media,0,boot));
    CHECK(fs_rd16(boot+510)==0xaa55 && fs_rd16(boot+11)==512);
    /* fx-sshchk: FORMAT's date/time serial (each case starts from the mkfs
     * medium again: fake_reset); main checks the same-hundredth reformat. */
    CHECK(fs_rd32(boot+(family==32 ? 67 : 39))==FORMAT_SERIAL);
    CHECK(!memcmp(boot+(family==32 ? 71 : 43),"TEST LABEL ",11));
    struct fat_volume *v=&s->volumes[drive].fat;
    OK(fake_raw_read(&media,v->reserved,first));
    OK(fake_raw_read(&media,v->reserved+v->fat_sectors,mirror));
    CHECK(!memcmp(first,mirror,512));
    OK(fake_raw_read(&media,family==32 ? v->data_sector : v->root_sector,root));
    CHECK(root[11]==8 && !memcmp(root,"TEST LABEL ",11));
    if (family==32) {
        OK(fake_raw_read(&media,6,mirror)); CHECK(!memcmp(boot,mirror,512));
        OK(fake_raw_read(&media,1,first)); CHECK(fs_rd32(first)==0x41615252 && fs_rd32(first+484)==0x61417272);
    }
    static struct vfs_table table; OK(vfs_table_init(&s->vfs,&table,drive));
    int fd=vfs_open(&table,"/new.txt",VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t done; OK(vfs_write(&table,fd,"hello",5,&done)); CHECK(done==5); OK(vfs_close(&table,fd));
    OK(vfs_flush_drive(&table,drive)); vfs_table_destroy(&table);
    OK(storage_remove_removable(s,&media.dev,false));
    struct scan_result scan=independent_scan(media.fd,0);
    CHECK(!scan.corrupt && !scan.crosslinks && !scan.lost && !scan.divergent && !scan.dirty);
    if (drive<2) OK(storage_add_floppy(s,&media.dev,drive));
    else { s->next_drive=drive; OK(storage_add_removable(s,&media.dev)); }
    CHECK(s->vfs.volumes[drive]->type==family);
    stop(s);
}
static void refusals(void)
{
    struct storage *s=start(0);
    struct ciuki_media_format good=request(0), r;
    OK(storage_format_removable(s,&good,false)); good.flags=CIUKI_FORMAT_QUICK;
    unsigned writes=media.writes;
    r=good; r.generation++; CHECK(storage_format_removable(s,&r,true)==-FS_EIO);
    r=good; r.filesystem=7; CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    /* fx-usbstick round 5: 8 is CIUKI_FORMAT_LONG_LABEL; 16 is undefined. The
     * flag needs the 104-byte record, and a FAT label stays 11 bytes there. */
    r=good; r.flags=16; CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=good; r.size=CIUKI_MEDIA_FORMAT_V1_SIZE; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL;
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=good; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; strcpy(r.long_label,"TWELVE CHARS");
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=good; memset(r.label,'X',12); CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=good; memcpy(r.label,"bad/name",9); CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=good; r.filesystem=32; CHECK(storage_format_removable(s,&r,true)==-FS_EOPNOTSUPP);
    s->volumes[0].removable=false; r=good; CHECK(storage_format_removable(s,&r,true)==-FS_EROFS);
    s->volumes[0].removable=true;
    media.dev.write_cache_state=BLKDEV_CACHE_UNKNOWN; r=good;
    CHECK(storage_format_removable(s,&r,true)==-FS_EROFS);
    media.dev.write_cache_state=BLKDEV_CACHE_ENABLED;
    CHECK(media.writes==writes && s->volumes[0].present);
    CHECK(storage_activate_removable(s,&media.dev)==1);
    static struct vfs_table table; OK(vfs_table_init(&s->vfs,&table,0));
    int fd=vfs_open(&table,"/busy.txt",VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0);
    writes=media.writes;
    r=good; CHECK(storage_format_removable(s,&r,true)==-FS_EBUSY);
    CHECK(media.writes==writes); OK(vfs_close(&table,fd));
    /* The system's unrelated C: cwd does not block this drive. A cwd inside
     * this drive does, even without an open file descriptor. */
    table.cwd_cluster[0]=2; r=good; CHECK(storage_format_removable(s,&r,true)==-FS_EBUSY);
    CHECK(media.writes==writes); table.cwd_cluster[0]=0; vfs_table_destroy(&table);
    s->volumes[5].present=true; s->volumes[5].removable=true; s->volumes[5].part.parent=&media.dev;
    r=good; CHECK(storage_format_removable(s,&r,true)==-FS_EBUSY);
    CHECK(media.writes==writes); s->volumes[5].present=false;
    stop(s);
}
static void failures(void)
{
    /* Failures before destructive metadata, during writes, and at flush
     * never publish an uncertain FAT. No write retry or forced downgrade. */
    for (unsigned fault=0;fault<4;fault++) {
        struct storage *s=start(0);
        struct ciuki_media_format r=request(0); OK(storage_format_removable(s,&r,false));
        r.flags=fault ? CIUKI_FORMAT_QUICK : 0;
        if (!fault) media.fail_read=2;
        if (fault==1) media.fail_write=1;
        if (fault==2) media.fail_flush_call=media.flush_calls+2;
        if (fault==3) { observed_storage=s; observed_drive=0; replace_medium=true; guard_checked=false; r.flags=0; }
        CHECK(storage_format_removable(s,&r,true)<0);
        observed_storage=0;
        CHECK(!s->vfs.volumes[0]);
        if (fault==1 || fault==2) CHECK(s->volumes[0].present && s->volumes[0].unformatted);
        stop(s);
    }
}
static void cancellation(void)
{
    for (unsigned attempt=0;attempt<4;attempt++) {
        unsigned phase=attempt<3 ? attempt+1 : CIUKI_FORMAT_PHASE_METADATA;
        cancel_invalidation_error=attempt==3;
        struct storage *s=start(0); struct ciuki_media_format r=request(0);
        if (phase==CIUKI_FORMAT_PHASE_SCAN) {
            CHECK(storage_activate_removable(s,&media.dev)==1);
            static struct vfs_table table; OK(vfs_table_init(&s->vfs,&table,0));
            int fd=vfs_open(&table,"/keep.txt",VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0);
            size_t done=0; OK(vfs_write(&table,fd,"intact",6,&done)); CHECK(done==6); OK(vfs_close(&table,fd));
            OK(vfs_flush_drive(&table,0)); vfs_table_destroy(&table);
        }
        OK(storage_format_removable(s,&r,false));
        r.flags=phase==CIUKI_FORMAT_PHASE_TRACKS ? CIUKI_FORMAT_LOW_LEVEL : phase==CIUKI_FORMAT_PHASE_METADATA ? CIUKI_FORMAT_QUICK : 0;
        cancel_phase=phase; cancel_seen=progress_seen=0;
        observed_storage=s; observed_drive=0; guard_checked=false;
        CHECK(storage_format_removable(s,&r,true)==(cancel_invalidation_error ? -FS_EIO : -CIUKI_ECANCELED));
        observed_storage=0; cancel_phase=0;
        CHECK(cancel_seen==1 && progress_seen && s->volumes[0].present);
        if (phase==CIUKI_FORMAT_PHASE_SCAN) CHECK(s->vfs.volumes[0] && !s->volumes[0].unformatted);
        else CHECK(!s->vfs.volumes[0] && s->volumes[0].unformatted);
        struct ciuki_media_format_status status={.version=CIUKI_MEDIA_VERSION,.size=sizeof(status),.drive=0,.generation=media.dev.media_generation};
        OK(storage_format_status(s,&status,false));
        CHECK(status.state==(cancel_invalidation_error ? CIUKI_FORMAT_FAILED : CIUKI_FORMAT_CANCELLED));
        CHECK(status.error==(cancel_invalidation_error ? FS_EIO : CIUKI_ECANCELED));
        CHECK(storage_format_status(s,&status,true)==-FS_ENOENT);
        status.generation++; CHECK(storage_format_status(s,&status,false)==-FS_EIO); status.generation--;
        status.reserved=1; CHECK(storage_format_status(s,&status,false)==-FS_EINVAL); status.reserved=0;
        uint8_t boot[512]; fake_power_loss(&media); OK(fake_raw_read(&media,0,boot));
        CHECK((fs_rd16(boot+510)==0xaa55)==(phase==CIUKI_FORMAT_PHASE_SCAN));
        if (phase==CIUKI_FORMAT_PHASE_SCAN) {
            static struct vfs_table table; OK(vfs_table_init(&s->vfs,&table,0));
            int fd=vfs_open(&table,"/keep.txt",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
            char text[6]; size_t done=0; OK(vfs_read(&table,fd,text,sizeof(text),&done)); CHECK(done==6 && !memcmp(text,"intact",6));
            OK(vfs_close(&table,fd)); vfs_table_destroy(&table);
        }
        /* The retained raw identity can be formatted again without ejecting. */
        r=request(0); OK(storage_format_removable(s,&r,false)); CHECK(!!(r.flags&CIUKI_FORMAT_UNFORMATTED)==(phase!=CIUKI_FORMAT_PHASE_SCAN));
        r.flags=CIUKI_FORMAT_QUICK; OK(storage_format_removable(s,&r,true));
        OK(storage_format_status(s,&status,false)); CHECK(status.state==CIUKI_FORMAT_DONE && !status.error && s->vfs.volumes[0]);
        stop(s);
    }
    cancel_invalidation_error=false;
    CHECK(commit_refused);
    puts("PASS fx-bc fm2 Format: real per-phase progress, read-only status, stale/reserved checks, track/surface/metadata cancellation, invalid boot after power loss, retry and commit refusal");
}
static int partition_read(struct blkdev *dev, uint64_t lba, uint32_t n, void *buf)
{
    struct fake *f=dev->ctx;
    if (!lba && n==1) {
        uint8_t *b=buf; memset(b,0,512); b[450]=6;
        fs_wr32(b+454,2048); fs_wr32(b+458,(uint32_t)f->dev.capacity); fs_wr16(b+510,0xaa55); return 0;
    }
    return lba>=2048 ? f->dev.read(&f->dev,lba-2048,n,buf) : -FS_EIO;
}
static int partition_write(struct blkdev *dev, uint64_t lba, uint32_t n, const void *buf)
{
    struct fake *f=dev->ctx; CHECK(lba>=2048); /* Format must never alter the partition table. */
    return f->dev.write(&f->dev,lba-2048,n,buf);
}
static int partition_flush(struct blkdev *dev)
{ struct fake *f=dev->ctx; return f->dev.flush(&f->dev); }
static void editor_lease(void)
{
    struct storage *s=storage_get(); OK(storage_setup(s,0));
    struct blkdev boot={.sector_size=512,.capacity=4096};
    s->raw[0].dev=&boot;s->raw[1].dev=&media.dev;
    struct storage_caller owner={.pid=77,.administrator=true},other={.pid=78,.administrator=true};
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    CHECK(storage_disk_control(s,0,&owner,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EROFS);
    CHECK(storage_disk_control(s,1,&owner,DISK_LEASE_ACQUIRE,&info,sizeof(info))==-EPERM);
    OK(storage_disk_control(s,1,&owner,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    uint8_t data[512]={0};
    CHECK(storage_disk_io(s,1,&other,true,100*512,data,512)==-EACCES);
    CHECK(storage_disk_io(s,1,&owner,true,100*512,data,512)<0); /* table-only lease */
    struct ciuki_disk_lease lease={.version=CIUKI_DISK_VERSION,.size=sizeof(lease)};
    CHECK(storage_disk_control(s,1,&owner,DISK_PUBLISH,&lease,sizeof(lease))==-EPERM);
    CHECK(storage_disk_control(s,1,&owner,DISK_SET_PHASE,&lease,sizeof(lease))==-EPERM);
    struct ciuki_disk_request release={.version=CIUKI_DISK_VERSION,.size=sizeof(release)};
    OK(storage_disk_control(s,1,&owner,DISK_LEASE_RELEASE,&release,sizeof(release)));
    info=(struct ciuki_disk_info){.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    s->volumes[4].present=true; s->volumes[4].disk=1; s->volumes[4].part.parent=&media.dev;
    s->volumes[4].fat.mounted=true; s->volumes[4].fat.readonly=false;
    OK(storage_disk_control(s,1,&owner,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    CHECK(s->volumes[4].fat.mounted); /* admission never detaches */
    OK(storage_disk_control(s,1,&owner,DISK_LEASE_RELEASE,&release,sizeof(release)));
    s->volumes[4].present=false; s->volumes[4].fat.mounted=false;
    OK(storage_disk_control(s,1,&owner,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    storage_disk_exit(s,owner.pid);
    CHECK(storage_disk_io(s,1,&owner,true,100*512,data,512)==-EACCES);
    stop(s);
}
/* Test adapter only; the production path streams the caller's snapshot. */
static int fixture_copy(void *ctx,uint32_t offset,void *buffer,uint32_t bytes,bool output)
{ if (output) memcpy((uint8_t *)ctx+offset,buffer,bytes); else memcpy(buffer,(uint8_t *)ctx+offset,bytes); return 0; }
static int storage_floppy_image(struct storage *s,struct ciuki_floppy_image *r,void *image,bool write)
{ return storage_floppy_copy(s,r,fixture_copy,image,write); }
static void readonly_copy(void)
{
    struct storage *s=start(0);
    CHECK(s->volumes[0].fat.readonly && !s->volumes[0].fat.writable_session);
    void *image=malloc((size_t)media.dev.capacity*512); CHECK(image);
    struct ciuki_floppy_image r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=0,
        .generation=media.dev.media_generation,.sectors=(uint32_t)media.dev.capacity};
    unsigned writes=media.writes;
    OK(storage_floppy_image(s,&r,image,false));
    CHECK(s->volumes[0].fat.readonly && media.writes==writes);
    free(image); stop(s);
}
static void blank_and_copy(void)
{
    struct storage *s=storage_get(); OK(storage_setup(s,0));
    uint8_t blank[512]={0}; OK(fake_raw_write(&media,0,blank));
    OK(storage_add_floppy(s,&media.dev,0));
    CHECK(s->volumes[0].unformatted && s->volumes[0].present && !s->vfs.volumes[0]);
    struct ciuki_media_format r=request(0); OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && r.filesystem==12);
    r.flags=CIUKI_FORMAT_QUICK; OK(storage_format_removable(s,&r,true));
    CHECK(!s->volumes[0].unformatted && s->vfs.volumes[0]);
    /* File-backed FAT12 snapshot fixture, not a qualified DOS rescue payload.
     * Check file bytes through the production VFS after the raw publication. */
    static const char *const files[]={"/DATA1.TXT","/DATA2.TXT","/DATA3.TXT"};
    static const char payload[]="fx-cp-setup snapshot fixture (not executable)";
    static struct vfs_table table;
    OK(vfs_table_init(&s->vfs,&table,0));
    for (unsigned i=0;i<3;i++) {
        int fd=vfs_open(&table,files[i],VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0);
        size_t done=0; OK(vfs_write(&table,fd,payload,sizeof(payload),&done)); CHECK(done==sizeof(payload)); OK(vfs_close(&table,fd));
    }
    OK(vfs_flush_drive(&table,0)); vfs_table_destroy(&table);
    size_t image_bytes=(size_t)media.dev.capacity*512;
    uint8_t *image=malloc(image_bytes*2); CHECK(image);
    struct ciuki_floppy_image c={.version=CIUKI_MEDIA_VERSION,.size=sizeof(c),.drive=0,
        .generation=media.dev.media_generation,.sectors=(uint32_t)media.dev.capacity};
    s->volumes[0].formatting=true;
    CHECK(storage_floppy_image(s,&c,image,false)==-FS_EBUSY && s->volumes[0].formatting);
    s->volumes[0].formatting=false;
    OK(storage_floppy_image(s,&c,image,false));
    memcpy(image+image_bytes,image,image_bytes);
    c.flags=CIUKI_FLOPPY_COMPARE;
    uint8_t changed[512]; OK(fake_raw_read(&media,c.sectors-1,changed)); changed[511]^=1;
    OK(fake_raw_write(&media,c.sectors-1,changed));
    unsigned unchanged_writes=media.writes;
    CHECK(storage_floppy_image(s,&c,image,true)==-FS_EAGAIN);
    CHECK(media.writes==unchanged_writes && s->vfs.volumes[0] && !s->volumes[0].unformatted);
    uint8_t retained[512]; OK(fake_raw_read(&media,c.sectors-1,retained)); CHECK(!memcmp(retained,changed,512));
    memcpy(image+image_bytes+(c.sectors-1)*512,changed,512);
    unsigned writes=media.writes;
    c.sectors--; CHECK(storage_floppy_image(s,&c,image,true)==-FS_EINVAL); c.sectors++;
    c.generation++; CHECK(storage_floppy_image(s,&c,image,true)==-FS_EIO); c.generation--;
    CHECK(writes==media.writes);
    unsigned first_event=media.events;
    OK(storage_floppy_image(s,&c,image,true));
    CHECK(s->vfs.volumes[0] && !s->volumes[0].unformatted);
    unsigned zero_writes=0; uint64_t previous=0;
    for (unsigned i=first_event;i<media.events;i++) if (media.trace[i].kind=='W') {
        uint64_t lba=media.trace[i].lba;
        if (!lba) { zero_writes++; if (zero_writes==2) CHECK(previous==c.sectors-1); }
        previous=lba;
    }
    CHECK(zero_writes==2); /* invalidate first, publish only after every data sector */
    uint8_t boot[512]; OK(fake_raw_read(&media,0,boot)); CHECK(!memcmp(boot,image,512));
    OK(vfs_table_init(&s->vfs,&table,0));
    for (unsigned i=0;i<3;i++) {
        int fd=vfs_open(&table,files[i],VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
        char bytes[sizeof(payload)]; size_t done=0;
        OK(vfs_read(&table,fd,bytes,sizeof(bytes),&done)); CHECK(done==sizeof(payload) && !memcmp(bytes,payload,sizeof(payload))); OK(vfs_close(&table,fd));
    }
    vfs_table_destroy(&table);
    c.flags=0; /* The following case tests a destructive raw-copy failure. */
    media.fail_write=20; CHECK(storage_floppy_image(s,&c,image,true)<0);
    CHECK(!s->vfs.volumes[0] && s->volumes[0].unformatted);
    OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd16(boot+510)!=0xaa55);
    fake_power_loss(&media); OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd16(boot+510)!=0xaa55);
    CHECK(!s->volumes[0].read_gate);
    OK(storage_floppy_image(s,&c,image,true));
    CHECK(s->vfs.volumes[0] && !s->volumes[0].unformatted && s->volumes[0].read_gate);
    OK(vfs_table_init(&s->vfs,&table,0));
    int created=vfs_open(&table,"/AFTER.TXT",VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); CHECK(created>=0);
    size_t after_bytes=0; OK(vfs_write(&table,created,"after",5,&after_bytes)); CHECK(after_bytes==5);
    OK(vfs_commit(&table,created)); OK(vfs_close(&table,created)); vfs_table_destroy(&table);
    free(image); stop(s);
}
static void floppy_publication_failure(void)
{
    struct storage *s=start(0);
    uint8_t *image=malloc((size_t)media.dev.capacity*512); CHECK(image);
    struct ciuki_floppy_image r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=0,
        .generation=media.dev.media_generation,.sectors=(uint32_t)media.dev.capacity};
    OK(storage_floppy_image(s,&r,image,false));
    /* The final single-sector publication fails once. Cleanup must leave a
     * durable invalid boot sector while retaining the original error. */
    media.fail_write_call=media.writes+r.sectors+1;
    CHECK(storage_floppy_image(s,&r,image,true)<0);
    uint8_t boot[512]; OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd16(boot+510)!=0xaa55);
    CHECK(!s->vfs.volumes[0] && s->volumes[0].unformatted);
    fake_power_loss(&media); OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd16(boot+510)!=0xaa55);
    free(image); stop(s);
    puts("PASS floppy boot publication: sector zero last, failed data/final writes unpublish the disk and retain an invalid boot signature after power loss");
}
static void low_level_format(void)
{
    struct storage *s=start(0); struct ciuki_media_format r=request(0);
    OK(storage_format_removable(s,&r,false)); r.flags=CIUKI_FORMAT_LOW_LEVEL;
    unsigned before=formatted_tracks; OK(storage_format_removable(s,&r,true));
    CHECK(formatted_tracks==before+160 && s->vfs.volumes[0]);
    stop(s);
}
static void bad_clusters(void)
{
    struct storage *s=start(0);
    struct ciuki_media_format r=request(0); OK(storage_format_removable(s,&r,false)); r.flags=0;
    uint32_t lba=s->volumes[0].fat.data_sector+17;
    media.fail_read=lba;
    OK(storage_format_removable(s,&r,true));
    struct fat_volume *v=&s->volumes[0].fat;
    uint32_t cluster=2+(lba-v->data_sector)/v->spc, offset=cluster+cluster/2;
    uint8_t fat[1024];
    for (unsigned copy=0;copy<2;copy++) {
        OK(fake_raw_read(&media,v->reserved+copy*v->fat_sectors+offset/512,fat));
        OK(fake_raw_read(&media,v->reserved+copy*v->fat_sectors+offset/512+1,fat+512));
        uint16_t value=fs_rd16(fat+offset%512);
        CHECK((cluster&1 ? value>>4 : value&0xfff)==0xff7);
    }
    media.fail_read=UINT64_MAX;
    stop(s);
}
static void partition_and_family(void)
{
    struct storage *s=storage_get(); OK(storage_setup(s,0));
    struct blkdev partitioned={.read=partition_read,.write=partition_write,.flush=partition_flush,
        .capacity=media.dev.capacity+2048,.sector_size=512,.media_generation=media.dev.media_generation,
        .write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=&media};
    OK(storage_add_removable(s,&partitioned));
    struct ciuki_media_format r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.supported_filesystems==CIUKI_FORMAT_FAT16 && s->volumes[4].partition);
    r.filesystem=12; r.flags=CIUKI_FORMAT_QUICK; unsigned writes=media.writes;
    CHECK(storage_format_removable(s,&r,true)==-FS_EOPNOTSUPP && media.writes==writes);
    r.filesystem=16; OK(storage_format_removable(s,&r,true));
    uint8_t boot[512]; OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd32(boot+28)==2048);
    OK(storage_remove_removable(s,&partitioned,false));
    stop(s);
    /* Whole USB media may change family without an inconsistent MBR. */
    s=start(4); r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.supported_filesystems&CIUKI_FORMAT_FAT12);
    r.filesystem=12; r.flags=CIUKI_FORMAT_QUICK;
    OK(storage_format_removable(s,&r,true)); CHECK(s->vfs.volumes[4]->type==12);
    OK(storage_remove_removable(s,&media.dev,false));
    struct scan_result scan=independent_scan(media.fd,0);
    CHECK(!scan.corrupt && !scan.crosslinks && !scan.lost && !scan.divergent && !scan.dirty);
    stop(s);
}
static void fixed_generation_zero(void)
{
    struct storage *s=storage_get(); OK(storage_setup(s,0));
    uint32_t generation=media.dev.media_generation; media.dev.media_generation=0;
    s->raw[0].dev=&media.dev;
    struct partition p={.count=media.dev.capacity,.type=6};
    struct ciuki_disk_format r={.filesystem=16,.flags=CIUKI_FORMAT_QUICK,.label="FIXED"};
    vfs_lock(&s->vfs,0); int e=storage_format_partition(s,0,&p,&r); vfs_unlock(&s->vfs); OK(e);
    uint8_t boot[512]; OK(fake_raw_read(&media,0,boot)); CHECK(fs_rd16(boot+510)==0xaa55 && !memcmp(boot+43,"FIXED      ",11));
    CHECK(fs_rd32(boot+39)==FORMAT_SERIAL);   /* fx-sshchk: was 1 for every partition (previous serial 0 + 1) */
    media.dev.media_generation=generation; stop(s);
    puts("PASS shared formatter: fixed partition with generation zero bypasses removable-only cancellation state");
}
/* fx-usbstick round 3: FORMAT on a disk with 4 KiB logical blocks writes
 * BPB_BytsPerSec 4096 and counts every structure in those sectors (as
 * dosfstools mkfs.fat with the device's sector size), with the cluster a
 * 512-byte disk of the same size gets, and issues whole 4 KiB blocks only.
 * The device keeps 512-byte addressing (capacity in 512-byte units,
 * logical_block_size 4096). run_format_tests then checks every image with
 * fsck.fat -n and reads the files written here with mtools. */
static int (*fake_write)(struct blkdev *, uint64_t, uint32_t, const void *);
static unsigned format_writes_4k, unaligned_format_writes;
static int write4k(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{
    struct storage *s=observed_storage;
    if (s) {
        const struct storage_volume *v=&s->volumes[observed_drive];
        uint32_t phase=__atomic_load_n(&v->format_phase,__ATOMIC_ACQUIRE);
        /* FORMAT's own writes: metadata and the boot publication (the
         * mount afterwards writes through the cache in 512-byte units). */
        if (v->formatting && (phase==CIUKI_FORMAT_PHASE_METADATA ||
            (phase==CIUKI_FORMAT_PHASE_COMMIT && !__atomic_load_n(&v->format_completed,__ATOMIC_ACQUIRE)))) {
            format_writes_4k++;
            if (lba%8 || n%8) unaligned_format_writes++;
        }
    }
    return fake_write(d,lba,n,buf);
}
static void open4k(const char *path, uint32_t generation)
{
    OK(fake_open(&media,path)); media.dev.logical_block_size=4096; media.dev.media_generation=generation;
    fake_write=media.dev.write; media.dev.write=write4k;
    format_writes_4k=unaligned_format_writes=0;
}
static void format4k(struct storage *s, unsigned drive, struct ciuki_media_format *r)
{
    observed_storage=s; observed_drive=drive; guard_checked=false;
    OK(storage_format_removable(s,r,true));
    observed_storage=0;
    CHECK(format_writes_4k && !unaligned_format_writes && !s->volumes[drive].formatting);
}
/* The boot sector of a 4096-byte logical sector at 512-byte unit lba. */
static void boot4k(uint64_t lba, uint8_t boot[4096])
{
    for (unsigned i=0;i<8;i++) OK(fake_raw_read(&media,lba+i,boot+i*512));
    CHECK(fs_rd16(boot+11)==4096 && fs_rd16(boot+510)==0xaa55 && boot[16]==2);
    for (unsigned i=512;i<4096;i++) CHECK(!boot[i]); /* the rest of the logical sector is zero */
}
static void write_file(struct storage *s, unsigned drive, const char *name, const char *text)
{
    static struct vfs_table table; OK(vfs_table_init(&s->vfs,&table,drive));
    int fd=vfs_open(&table,name,VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t done; OK(vfs_write(&table,fd,text,strlen(text),&done)); CHECK(done==strlen(text)); OK(vfs_close(&table,fd));
    OK(vfs_flush_drive(&table,drive)); vfs_table_destroy(&table);
}
static void sector4k(const char *blank, const char *fat16, const char *mbr)
{
    /* 1. A blank 512 MiB disk (no 55AAh): the empty letter offers FAT16
     * and FAT32; Quick FAT32 with a 4 KiB cluster (fatgen103 for 512 MiB,
     * one sector here), 32 reserved sectors, FSInfo 1, backup 6. */
    open4k(blank,41);
    struct storage *s=storage_get(); OK(storage_setup(s,0)); OK(storage_add_removable(s,&media.dev));
    CHECK(s->volumes[4].present && s->volumes[4].unformatted && !s->vfs.volumes[4]);
    struct ciuki_media_format r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && r.filesystem==32 && r.sectors==media.dev.capacity);
    CHECK(r.supported_filesystems==(CIUKI_FORMAT_FAT16|CIUKI_FORMAT_FAT32));
    r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"stick4k",8);
    format4k(s,4,&r);
    CHECK(r.cluster_bytes==4096 && r.sectors==media.dev.capacity && !strcmp(r.label,"STICK4K"));
    static uint8_t boot[4096], other[4096];
    boot4k(0,boot);
    uint32_t total=fs_rd32(boot+32), fat=fs_rd32(boot+36);
    CHECK(boot[13]==1 && fs_rd16(boot+14)==32 && !fs_rd16(boot+17) && !fs_rd16(boot+19) && !fs_rd16(boot+22));
    CHECK(total==media.dev.capacity/8 && fs_rd32(boot+44)==2 && fs_rd16(boot+48)==1 && fs_rd16(boot+50)==6 && !fs_rd32(boot+28));
    uint32_t clusters=total-32-2*fat;
    CHECK(fat==((uint64_t)(total-32+2)*32+32767)/32768 && clusters>=65541);
    CHECK(fs_rd32(boot+67)==FORMAT_SERIAL && !memcmp(boot+71,"STICK4K    ",11) && !memcmp(boot+82,"FAT32   ",8));
    boot4k(6*8,other); CHECK(!memcmp(boot,other,4096));
    uint8_t info[512]; OK(fake_raw_read(&media,1*8,info));
    CHECK(fs_rd32(info)==0x41615252 && fs_rd32(info+484)==0x61417272 && fs_rd32(info+488)==clusters-1 && fs_rd16(info+510)==0xaa55);
    OK(fake_raw_read(&media,7*8,other)); CHECK(!memcmp(info,other,512));
    /* FAT[0] and the root's FAT[2] in both copies (FAT[1] carries the
     * mount's in-use mark), the label in cluster 2. */
    for (unsigned copy=0;copy<2;copy++) {
        OK(fake_raw_read(&media,(32+copy*fat)*8,other)); CHECK(fs_rd32(other)==0x0ffffff8u && fs_rd32(other+8)==0x0fffffffu);
    }
    OK(fake_raw_read(&media,(32+2*fat)*8,other)); CHECK(!memcmp(other,"STICK4K    ",11) && other[11]==8);
    struct fat_volume *v=&s->volumes[4].fat;
    CHECK(s->vfs.volumes[4]==v && v->type==32 && v->spc==8 && v->reserved==256 && !v->readonly);
    CHECK(s->volumes[4].identity.kind==STORAGE_IDENTITY_FAT && fs_rd32(s->volumes[4].identity.boot+41)==FORMAT_SERIAL);
    write_file(s,4,"/FAT32.TXT","formatted by CiukiOS on 4 KiB blocks\n");
    OK(storage_remove_removable(s,&media.dev,false));
    s->next_drive=4; OK(storage_add_removable(s,&media.dev)); CHECK(s->vfs.volumes[4] && s->vfs.volumes[4]->type==32);
    OK(storage_remove_removable(s,&media.dev,false));
    stop(s); fake_close(&media);
    /* 2. A mkfs.fat -S 4096 FAT16 superfloppy (64 MiB): mounted with its
     * 4 KiB cluster; FAT12 and FAT16 offered (FAT32 needs 65,525
     * clusters); a full FAT16 FORMAT scans in whole blocks. */
    open4k(fat16,43);
    s=start(4); r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==16 && r.cluster_bytes==4096 && r.supported_filesystems==(CIUKI_FORMAT_FAT12|CIUKI_FORMAT_FAT16));
    r.filesystem=12; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"FAT12K",7);
    format4k(s,4,&r);
    CHECK(r.cluster_bytes==32768 && s->vfs.volumes[4]->type==12 && s->volumes[4].fat.spc==64);
    boot4k(0,boot); CHECK(boot[13]==8 && fs_rd16(boot+14)==1 && fs_rd16(boot+17)==512 && fs_rd16(boot+19)==16384);
    r=request(4); r.filesystem=16; r.flags=0; memcpy(r.label,"FAT16K",7);
    unsigned reads=media.reads; format_writes_4k=0;
    format4k(s,4,&r);
    CHECK(media.reads-reads>=media.dev.capacity && r.cluster_bytes==4096 && s->vfs.volumes[4]->type==16);
    boot4k(0,boot);
    CHECK(boot[13]==1 && fs_rd16(boot+14)==1 && fs_rd16(boot+17)==512 && fs_rd16(boot+19)==16384 && !fs_rd32(boot+32));
    CHECK(fs_rd16(boot+22)==((16384-1-4+2)*16+32767)/32768 && !memcmp(boot+43,"FAT16K     ",11) && !memcmp(boot+54,"FAT16   ",8));
    write_file(s,4,"/FAT16.TXT","FAT16 on 4 KiB blocks\n");
    OK(storage_remove_removable(s,&media.dev,false));
    stop(s); fake_close(&media);
    /* 3. An MBR partition (type 0Eh) at 4 KiB block 256 of a 4 KiB disk:
     * the family stays FAT16, BPB_HiddSec counts logical sectors (256),
     * and FORMAT never writes the partition table. */
    open4k(mbr,47);
    s=start(4); CHECK(s->volumes[4].partition==1 && s->volumes[4].part.start==2048);
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==16 && r.supported_filesystems==CIUKI_FORMAT_FAT16);
    uint8_t table[512]; OK(fake_raw_read(&media,0,table));
    r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"PART4K",7);
    format4k(s,4,&r);
    OK(fake_raw_read(&media,0,other)); CHECK(!memcmp(table,other,512));
    boot4k(2048,boot); CHECK(fs_rd32(boot+28)==256 && fs_rd16(boot+19)==16384 && boot[13]==1);
    write_file(s,4,"/PART.TXT","partition on 4 KiB blocks\n");
    OK(storage_remove_removable(s,&media.dev,false));
    stop(s); fake_close(&media);
    puts("PASS fx-usbstick round 3 FORMAT on 4 KiB logical blocks: BPB_BytsPerSec 4096, blank disk FAT32 quick, superfloppy FAT12 quick and FAT16 full scan, MBR partition with BPB_HiddSec in logical sectors, whole-block writes only, remount");
}
int main(int argc, char **argv)
{
    CHECK(argc==4 || argc==7);
    fs_set_timestamp_clock(fixed_clock);
    CHECK(storage_format_serial(0)==FORMAT_SERIAL && storage_format_serial(FORMAT_SERIAL)==FORMAT_SERIAL+1u);
    for (unsigned i=0;i<3;i++) {
        OK(fake_open(&media,argv[i+1])); media.undo_enabled=true; media.dev.media_generation=19+i;
        unsigned family=i==0 ? 12 : i==1 ? 16 : 32;
        success(family,i==0 ? 0 : 4,true);
        success(family,i==0 ? 0 : 4,false);
        if (!i) { editor_lease(); readonly_copy(); blank_and_copy(); floppy_publication_failure(); low_level_format(); bad_clusters(); refusals(); failures(); cancellation(); }
        if (i==1) { partition_and_family(); fixed_generation_zero(); }
        fake_close(&media);
    }
    if (argc==7) sector4k(argv[4],argv[5],argv[6]);
    printf("PASS removable format: FAT12/16/32 quick/full, labels, remount/write, stale/fixed/busy/durability/failure refusals checks=%u\n",checks);
    return 0;
}
