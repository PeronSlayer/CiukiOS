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
    r=good; r.flags=8; CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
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
int main(int argc, char **argv)
{
    CHECK(argc==4);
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
    printf("PASS removable format: FAT12/16/32 quick/full, labels, remount/write, stale/fixed/busy/durability/failure refusals checks=%u\n",checks);
    return 0;
}
