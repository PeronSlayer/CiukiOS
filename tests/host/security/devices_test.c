/* H05: real native dispatch, disk driver/lease, media, time and recovery.
 * Only physical I/O and maintenance engines are spies. GPL-2.0-only */
#define CIUKI_LOCALTIME_HOST_MAIN unused_localtime_main
#include "../proc/localtime_test.c"
#undef main
#include "../../../src/kernel/drivers/disk_dev.c"
#include "../../../src/kernel/proc/syscalls_recovery.c"
#include "../../../apps/systools/sectest_model.h"   /* fx-secfix: the sectest raw-disk probe */

static unsigned backend_calls, raw_reads, raw_writes, raw_flushes, config_calls;
static bool busy_pagefile;
static int spy_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{ (void)d;raw_reads++;memset(out,lba ? 0x6c : 0,count*512);if(!lba) { ((uint8_t *)out)[510]=0x55;((uint8_t *)out)[511]=0xaa; }return 0; }
static int spy_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *in)
{ (void)d;(void)lba;(void)count;(void)in;raw_writes++;return 0; }
static int spy_flush(struct blkdev *d) { (void)d;raw_flushes++;return 0; }
bool storage_volume_pagefile(const struct storage *s,const struct fat_volume *v)
{ (void)s;(void)v;return busy_pagefile; }
int storage_publish_locked(struct storage *s,unsigned disk,unsigned drive,const struct partition *p,uint32_t *reasons)
{ (void)s;(void)disk;(void)drive;(void)p;(void)reasons;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_format_partition(struct storage *s,unsigned disk,const struct partition *p,struct ciuki_disk_format *r)
{ (void)s;(void)disk;(void)p;(void)r;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_partition_info(struct storage *s,unsigned disk,const struct partition *p,struct ciuki_disk_format *r)
{ (void)s;(void)disk;(void)p;(void)r;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_writer_start(struct storage *s) { (void)s;return 0; }
int storage_convert(struct storage *s,struct ciuki_media_convert *r,bool apply)
{ (void)s;(void)r;(void)apply;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_defrag(struct storage *s,struct ciuki_media_defrag *r,bool step)
{ (void)s;(void)r;(void)step;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_format_removable(struct storage *s,struct ciuki_media_format *r,bool apply)
{ (void)s;(void)r;(void)apply;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_format_status(struct storage *s,struct ciuki_media_format_status *r,bool cancel)
{ (void)s;(void)r;(void)cancel;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_floppy_copy(struct storage *s,struct ciuki_floppy_image *r,storage_floppy_copy_fn fn,void *ctx,bool write)
{ (void)s;(void)r;(void)fn;(void)ctx;(void)write;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_scandisk(unsigned drive,struct ciuki_scandisk *r,bool *schedule)
{ (void)drive;(void)r;*schedule=false;backend_calls++;return -FS_EOPNOTSUPP; }
int storage_scandisk_report(unsigned drive,struct ciuki_scandisk *r)
{ (void)drive;memset(r->found,0,sizeof(r->found));return 0; }
int storage_scan_progress(struct storage *s,unsigned drive,struct ciuki_scan_progress *r)
{
    (void)s;(void)drive;
    if (r->action!=CIUKI_SCAN_QUERY) backend_calls++;
    r->state=CIUKI_SCAN_CHECKING;r->percent=42;return 0;
}
int bootstat_schedule_scan(bool thorough) { (void)thorough;config_calls++;return 0; }
void bootstat_status(struct ciuki_recovery_status *s)
{ *s=(struct ciuki_recovery_status){.version=1,.size=sizeof(*s)}; }
int bootstat_configure(uint8_t disabled,uint8_t request)
{ (void)disabled;(void)request;config_calls++;return 0; }
int bootstat_enable(uint8_t skipped) { (void)skipped;config_calls++;return 0; }
static unsigned input_dispatch;
int grant_input_devctl(struct process *p,int32_t fd,uint32_t command,uint32_t address,uint32_t bytes)
{ (void)p;(void)fd;(void)address;(void)bytes;CHECK(command==INPUT_KEYBOARD_SET);input_dispatch++;return -EAGAIN; }
/* Admission is faked here; every predicate and enforcing operation is real. */
static void identity(struct process *p,uint32_t uid,bool admin)
{
    p->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=uid,
        .primary_gid=uid==0 ? 0 : uid==501 ? 546 : 545,
        .session_id=uid ? 1 : 0,.flags=uid ? CIUKI_CRED_INTERACTIVE : 0,
        .group_count=uid && admin ? 2 : 1,
        .groups={uid==0 ? 0 : uid==501 ? 546 : admin ? 544 : 545,uid && admin ? 545 : 0}};
    p->subject->role=0;
}
static int device(int fd,uint32_t command,void *record,unsigned bytes)
{
    CHECK(!ua_write(client->memory,USER,record,bytes));
    int e=call(CIUKI_SYS_DEVCTL,fd,command,USER,bytes,0);
    if (!e) CHECK(!ua_read(client->memory,record,USER,bytes));
    return e;
}
static int recovery(unsigned op,void *record,unsigned bytes)
{
    CHECK(!ua_write(client->memory,USER,record,bytes));
    struct trap_frame tf={.ebx=op,.ecx=USER,.edx=bytes};
    int e=recovery_syscall(&tf);
    if (!e) CHECK(!ua_read(client->memory,record,USER,bytes));
    return e;
}
/* fx-rawdisk: real native open/close, including failure cleanup. The older
 * raw_tests deliberately reuse SYSTEM-opened fds to test each I/O's issuer. */
static void expect_open(const char *path,uint32_t flags,int expected)
{
    unsigned descriptions=file_descriptions,refs=client->subject->refs;
    CHECK(!ua_write(client->memory,USER,path,strlen(path)+1));
    int fd=call(CIUKI_SYS_OPEN,USER,flags,0,0,0);
    CHECK(expected ? fd==expected : fd>=0);
    if(fd>=0) CHECK(!call(CIUKI_SYS_CLOSE,fd,0,0,0,0));
    CHECK(file_descriptions==descriptions && client->subject->refs==refs);
}
static void raw_open_tests(void)
{
    struct storage *s=storage_get();
    struct blkdev a={.capacity=4096,.sector_size=512,.read=spy_read,.write=spy_write,.flush=spy_flush},b=a,c=a;
    struct blkdev *devices[]={&a,&b,&c,&a}; /* ata3 aliases the whole system disk */
    const char *paths[]={"/dev/ata0","/dev/ata1","/dev/ata2","/dev/ata3"};
    const uint32_t modes[]={O_RDONLY,O_RDWR};
    unsigned io=raw_reads+raw_writes+raw_flushes;
    for(unsigned i=0;i<4;i++) s->raw[i].dev=devices[i];
    for(unsigned role=0;role<4;role++) {
        identity(client,role==0 ? 1001 : role==1 ? 501 : role==2 ? 500 : 0,role>=2);
        /* Legacy capability bits must never promote an ordinary subject. */
        client->setup_capability=client->network_capability=true;
        for(unsigned slot=0;slot<4;slot++) for(unsigned mode=0;mode<2;mode++)
            expect_open(paths[slot],modes[mode],role>=2 ? 0 : -EACCES);
        /* Control nodes expose public status/session operations. Private
         * commands, unlike disk data opens, are authorized at dispatch. */
        expect_open("/dev/media",O_RDONLY,0);
        expect_open("/dev/net",O_RDONLY,0);
        expect_open("/dev/mixer",O_RDONLY,0);
        for(unsigned slot=0;slot<4;slot++) {
            s->raw[slot].dev=0;
            expect_open(paths[slot],O_RDONLY,-ENXIO);
            s->raw[slot].dev=devices[slot];
        }
        /* No other raw-media, partition, memory or port nodes are published. */
        const char *absent[]={"/dev/ata0p1","/dev/cdrom","/dev/fd0","/dev/raw","/dev/mem","/dev/kmem","/dev/port"};
        for(unsigned i=0;i<sizeof(absent)/sizeof(absent[0]);i++) expect_open(absent[i],O_RDONLY,-ENOENT);
    }
    /* C: may be on another disk; all of its physical aliases stay private,
     * even in Setup mode where the ordinary ata0 boot-disk fallback is off. */
    s->volumes[2]=(struct storage_volume){.present=true,.disk=2,.part={.parent=&c}};
    s->raw[3].dev=&c;
    for(unsigned setup=0;setup<2;setup++) {
        s->setup_mode=setup;
        identity(client,500,true);
        expect_open(paths[2],O_RDONLY,0);
        expect_open(paths[3],O_RDWR,0);
        identity(client,0,true);
        expect_open(paths[2],O_RDONLY,0);
        expect_open(paths[3],O_RDWR,0);
    }
    s->setup_mode=false;memset(&s->volumes[2],0,sizeof(s->volumes[2]));
    identity(client,0,true);
    client->subject->live=false;expect_open(paths[1],O_RDONLY,-EACCES);client->subject->live=true;
    /* Group 0 or uid 0 in an interactive session does not confer SYSTEM. */
    client->subject->credential.session_id=1;
    expect_open(paths[0],O_RDONLY,-EACCES);expect_open(paths[1],O_RDONLY,-EACCES);
    identity(client,1001,false);
    struct security_subject *saved=client->subject;client->subject=0;
    CHECK(file_open(client,paths[1],O_RDONLY,0)==-EACCES);client->subject=saved;
    /* The explicit subject, not proc_current(), authorizes a brokered open. */
    struct file_description *d=file_description_new(O_RDONLY);CHECK(d);
    vfs_lock(space->vfs,0);
    CHECK(px_open_as_locked(space,space->root,paths[1],O_RDONLY,d,proc_supervisor()->subject)==0);
    vfs_unlock(space->vfs);file_description_close(d);
    for(unsigned i=0;i<4;i++) CHECK(!s->raw[i].lease.holder && !s->raw[i].lease.reads && !s->raw[i].lease.writes);
    CHECK(raw_reads+raw_writes+raw_flushes==io);
    client->setup_capability=client->network_capability=false;
    identity(client,0,true);memset(s->raw,0,sizeof(s->raw));
    puts("H05 open: Standard/Guest/admin/SYSTEM, all raw nodes/modes, aliases, moved C:, Setup, absent/stale/missing identities, public controls and no I/O/leaks PASS");
}
/* fx-isofix1: DISK_GET_PATH exposes controller ports, so the current issuer
 * must retain management authority even for a SYSTEM-opened descriptor. */
static void disk_path_tests(void)
{
    struct storage *s=storage_get();
    struct blkdev d={.capacity=4096,.sector_size=512,.media_generation=7,
        .read=spy_read,.write=spy_write,.flush=spy_flush};
    s->raw[1]=(struct storage_disk){.dev=&d,.controller=0x102,.hardware=0x12348086,
        .channel=2,.unit=1,.taskfile=0x1f0,.control=0x3f6};
    identity(client,0,true);
    int fd=file_open(client,"/dev/ata1",O_RDONLY,0);CHECK(fd>=0);
    unsigned effects=raw_reads+raw_writes+raw_flushes+backend_calls;
    struct disk_path_buffer {
        uint32_t before;
        struct ciuki_disk_path path;
        uint32_t after;
    } buffer, result;
    struct ciuki_disk_path expected={.version=CIUKI_DISK_VERSION,.size=sizeof(expected),
        .controller=0x102,.hardware=0x12348086,.channel=2,.unit=1,
        .taskfile=0x1f0,.control=0x3f6,.generation=7};
    for(unsigned role=0;role<5;role++) {
        identity(client,role==0 ? 1001 : role==1 ? 501 : role==2 ? 500 : 0,role>=2);
        s->setup_mode=role==4;
        client->setup_capability=true; /* does not promote Standard/Guest */
        if(role==4) client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
        memset(&buffer,0xa5,sizeof(buffer));
        buffer.path.version=CIUKI_DISK_VERSION;buffer.path.size=sizeof(buffer.path);
        CHECK(!ua_write(client->memory,USER,&buffer,sizeof(buffer)));
        int e=call(CIUKI_SYS_DEVCTL,fd,DISK_GET_PATH,USER+offsetof(struct disk_path_buffer,path),sizeof(buffer.path),0);
        CHECK(e==(role<2 ? -EPERM : 0));
        CHECK(!ua_read(client->memory,&result,USER,sizeof(result)));
        CHECK(result.before==buffer.before && result.after==buffer.after);
        CHECK(!memcmp(&result.path,role<2 ? &buffer.path : &expected,sizeof(expected)));
    }
    identity(client,0,true);s->setup_mode=false;client->setup_capability=false;
    /* Refusals leave even the request bytes untouched; no partial copy. */
    for(unsigned bad=0;bad<4;bad++) {
        buffer.path=(struct ciuki_disk_path){.version=CIUKI_DISK_VERSION,.size=sizeof(buffer.path)};
        unsigned bytes=sizeof(buffer.path);
        if(bad==0) buffer.path.version++;
        if(bad==1) buffer.path.size--;
        if(bad==2) bytes-=4;
        if(bad==3) bytes+=4;
        CHECK(!ua_write(client->memory,USER,&buffer,sizeof(buffer)));
        CHECK(call(CIUKI_SYS_DEVCTL,fd,DISK_GET_PATH,USER+offsetof(struct disk_path_buffer,path),bytes,0)==
              (bad==0 ? -EOPNOTSUPP : -EINVAL));
        CHECK(!ua_read(client->memory,&result,USER,sizeof(result)) && !memcmp(&result,&buffer,sizeof(buffer)));
    }
    CHECK(call(CIUKI_SYS_DEVCTL,fd,DISK_GET_PATH,CIUKI_IMAGE_BASE+128,sizeof(expected),0)==-EFAULT);
    for(unsigned quarantined=0;quarantined<2;quarantined++) {
        s->raw[1].install_refused=!quarantined;d.quarantined=quarantined;
        struct ciuki_disk_path p={.version=CIUKI_DISK_VERSION,.size=sizeof(p)};
        CHECK(!device(fd,DISK_GET_PATH,&p,sizeof(p)) && p.install_refused==1);
    }
    CHECK(raw_reads+raw_writes+raw_flushes+backend_calls==effects);
    CHECK(!file_close(client,fd));memset(s->raw,0,sizeof(s->raw));
    puts("H05 DISK_GET_PATH: admin/SYSTEM/Setup, Standard/Guest refusal, version/size, bounded copies, refusal flags and no I/O PASS");
}
static void raw_tests(void)
{
    struct storage *s=storage_get();
    struct blkdev a={.capacity=4096,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.read=spy_read,.write=spy_write,.flush=spy_flush},b=a;
    s->raw[0].dev=&a;s->raw[1].dev=&b;
    int fd=file_open(client,"/dev/ata0",O_RDWR,0),data=file_open(client,"/dev/ata1",O_RDWR,0);
    CHECK(fd>=0 && data>=0);
    uint8_t unchanged[512],after[512];memset(unchanged,0x83,sizeof(unchanged));
    unsigned before=raw_reads+raw_writes+raw_flushes;
    for(unsigned kind=0;kind<4;kind++) {
        identity(client,kind==0 ? 1001 : kind==1 ? 501 : kind==2 ? 500 : 1000,kind>=2);
        client->setup_capability=client->network_capability=client->recovery_capability=true;
        CHECK(!ua_write(client->memory,USER,unchanged,sizeof(unchanged)));
        CHECK(call(CIUKI_SYS_PREAD,fd,USER,512,512,0)==-EPERM);
        CHECK(call(CIUKI_SYS_PWRITE,fd,USER,512,0,0)==-EPERM);
        CHECK(!ua_read(client->memory,after,USER,sizeof(after)) && !memcmp(after,unchanged,sizeof(after)));
        if(kind<2) CHECK(call(CIUKI_SYS_PREAD,data,USER,512,0,0)==-EPERM);
    }
    CHECK(raw_reads==before+2 && !raw_writes && !raw_flushes); /* admin metadata walks only */
    CHECK(call(CIUKI_SYS_PREAD,data,USER,512,0,0)==512);
    CHECK(call(CIUKI_SYS_PWRITE,data,USER,512,0,0)==-EPERM); /* no lease */
    struct ciuki_disk_info info={.version=1,.size=sizeof(info)};
    CHECK(!device(data,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    uint8_t mbr[512]={0};mbr[510]=0x55;mbr[511]=0xaa;CHECK(!ua_write(client->memory,USER,mbr,sizeof(mbr)));
    CHECK(call(CIUKI_SYS_PWRITE,data,USER,512,0,0)==512 && raw_writes==1);
    CHECK(!call(CIUKI_SYS_FSYNC,data,0,0,0,0) && raw_flushes==1);
    /* An inherited SYSTEM-opened description and even the holder's PID do
     * not convey authority to Standard/Guest. Use the real native ioctls. */
    for(unsigned role=0;role<2;role++) {
        identity(client,role ? 501 : 1001,false);
        unsigned reads=raw_reads,writes=raw_writes,flushes=raw_flushes,calls=backend_calls;
        struct ciuki_disk_format f={.version=CIUKI_DISK_VERSION,.size=sizeof(f),.start=2048,.sectors=131072,.filesystem=32};
        struct ciuki_disk_rescan scan={.version=CIUKI_DISK_VERSION,.size=sizeof(scan),.start=2048,.sectors=131072};
        CHECK(device(data,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EPERM);
        CHECK(device(data,DISK_PARTITION_INFO,&f,sizeof(f))==-EPERM);
        CHECK(device(data,DISK_PARTITION_FORMAT,&f,sizeof(f))==-EPERM);
        CHECK(device(data,DISK_PARTITION_RESCAN,&scan,sizeof(scan))==-EPERM);
        struct ciuki_disk_path path={.version=CIUKI_DISK_VERSION,.size=sizeof(path)};
        CHECK(device(data,DISK_GET_PATH,&path,sizeof(path))==-EPERM);
        CHECK(raw_reads==reads && raw_writes==writes && raw_flushes==flushes && backend_calls==calls);
        CHECK(s->raw[1].lease.holder==client->pid && s->raw[1].lease.state==CIUKI_DISK_LEASE_HELD);
    }
    identity(client,0,true);
    struct process *parent=client,*child;
    struct proc_thread *child_thread=make_process(proc_supervisor(),&child);
    struct ciuki_spawn_fd inherited={.source=data,.target=7};
    CHECK(!proc_inherit(child,parent,&inherited,1));
    CHECK(file_fd(child,7)==file_fd(parent,data));
    client=child;g_current=child_thread->task;g_current->state=T_RUNNING;
    for(unsigned role=0;role<2;role++) {
        identity(client,role ? 501 : 1001,false);
        unsigned effects=raw_reads+raw_writes+raw_flushes+backend_calls;
        struct ciuki_disk_format f={.version=CIUKI_DISK_VERSION,.size=sizeof(f),.start=2048,.sectors=131072,.filesystem=32};
        struct ciuki_disk_rescan scan={.version=CIUKI_DISK_VERSION,.size=sizeof(scan),.start=2048,.sectors=131072};
        CHECK(device(7,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EPERM);
        CHECK(device(7,DISK_PARTITION_INFO,&f,sizeof(f))==-EPERM);
        CHECK(device(7,DISK_PARTITION_FORMAT,&f,sizeof(f))==-EPERM);
        CHECK(device(7,DISK_PARTITION_RESCAN,&scan,sizeof(scan))==-EPERM);
        struct ciuki_disk_path path={.version=CIUKI_DISK_VERSION,.size=sizeof(path)};
        CHECK(device(7,DISK_GET_PATH,&path,sizeof(path))==-EPERM);
        CHECK(raw_reads+raw_writes+raw_flushes+backend_calls==effects);
    }
    CHECK(!file_close(child,7));stop_collect(child);client=parent;
    g_current=client_thread->task;g_current->state=T_RUNNING;
    identity(client,1001,false); /* descriptor/holder PID cannot retain admin rights */
    CHECK(call(CIUKI_SYS_PREAD,data,USER,512,0,0)==-EPERM);
    CHECK(call(CIUKI_SYS_PWRITE,data,USER,512,0,0)==-EPERM);
    CHECK(call(CIUKI_SYS_FSYNC,data,0,0,0,0)==-EPERM);
    identity(client,1000,true);
    struct ciuki_disk_request release={.version=1,.size=sizeof(release)};
    CHECK(!device(data,DISK_LEASE_RELEASE,&release,sizeof(release)));
    s->raw[1].dev=&a; /* physical system disk alias */
    CHECK(call(CIUKI_SYS_PREAD,data,USER,512,512,0)==-EPERM);
    CHECK(!device(data,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    CHECK(!device(data,DISK_LEASE_RELEASE,&release,sizeof(release)));
    s->raw[1].dev=&b;
    s->volumes[4]=(struct storage_volume){.present=true,.disk=1,.part={.parent=&b},.fat={.mounted=true}};
    busy_pagefile=true;
    CHECK(!device(data,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    CHECK(s->volumes[4].fat.mounted); /* no implicit detach */
    CHECK(!device(data,DISK_LEASE_RELEASE,&release,sizeof(release)));
    busy_pagefile=false;memset(&s->volumes[4],0,sizeof(s->volumes[4]));
    CHECK(device(fd,DISK_LEASE_ACQUIRE,&info,sizeof(info))==-EPERM);
    identity(client,0,true);client->setup_capability=true;
    CHECK(device(fd,DISK_LEASE_ACQUIRE,&info,sizeof(info))==-EPERM); /* no Setup role */
    client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
    CHECK(device(fd,DISK_LEASE_ACQUIRE,&info,sizeof(info))==-EPERM); /* not Setup boot */
    s->setup_mode=true;
    CHECK(!device(fd,DISK_LEASE_ACQUIRE,&info,sizeof(info)));
    CHECK(call(CIUKI_SYS_PWRITE,fd,USER,512,0,0)==512);
    CHECK(!device(fd,DISK_LEASE_RELEASE,&release,sizeof(release)));
    s->setup_mode=false;client->setup_capability=false;
    CHECK(!file_close(client,fd) && !file_close(client,data));
    memset(s->raw,0,sizeof(s->raw));
    puts("H05 raw: managed data and alias denied, table-only admin I/O, inherited Standard/Guest editor ioctls without effects, actual issuer/lease/Setup role/boot/pagefile checks PASS");
}
/* fx-secfix: /System/tests/sectest's raw-disk probe (apps/systools/
 * sectest_model.c st_raw_disk_probe) through the real native open, pread
 * and close of the managed system disk ata0. su-01 (image a2a28c93) logged
 * result=-29: the old probe's read() is ESPIPE before any authority check
 * once fx-diskmgmt admits an administrator's open for its table sectors. */
static uint8_t probe_mbr[512];
static unsigned probe_table_reads,probe_data_reads;
static int probe_device_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    (void)d;
    if (!lba && count==1) { probe_table_reads++;memcpy(out,probe_mbr,512);return 0; }
    probe_data_reads++;memset(out,0x6c,count*512);return 0;
}
static int probe_open(void *ctx,const char *path)
{
    (void)ctx;CHECK(!ua_write(client->memory,USER,path,strlen(path)+1));
    return call(CIUKI_SYS_OPEN,USER,O_RDONLY,0,0,0);
}
static int probe_pread(void *ctx,int fd,void *buffer,uint32_t bytes,uint64_t offset)
{
    (void)ctx;
    int r=call(CIUKI_SYS_PREAD,fd,USER,bytes,(uint32_t)offset,(uint32_t)(offset>>32));
    if (r>0) CHECK(!ua_read(client->memory,buffer,USER,(uint32_t)r));
    return r;
}
static void probe_close(void *ctx,int fd) { (void)ctx;CHECK(!call(CIUKI_SYS_CLOSE,fd,0,0,0,0)); }
static void sectest_raw_tests(void)
{
    static const struct st_raw_io io={NULL,probe_open,probe_pread,probe_close};
    struct storage *s=storage_get();
    struct blkdev sys={.capacity=8192,.sector_size=512,.read=probe_device_read,.write=spy_write,.flush=spy_flush};
    memset(probe_mbr,0,sizeof(probe_mbr));probe_mbr[510]=0x55;probe_mbr[511]=0xaa;
    probe_mbr[446+4]=0x0c;probe_mbr[446+9]=0x08;probe_mbr[446+13]=0x10;   /* FAT32 LBA, start 2048, 4096 sectors */
    s->raw[0].dev=&sys;CHECK(!s->setup_mode && s->system_disk==0);
    unsigned effects=raw_writes+raw_flushes+backend_calls,descriptions=file_descriptions;
    /* The stale probe on the ready image's administrator: open admitted,
     * read() refused as unpositioned before the device is asked. */
    identity(client,1000,true);
    int fd=probe_open(NULL,"/dev/ata0");CHECK(fd>=0);
    CHECK(call(CIUKI_SYS_READ,fd,USER,512,0,0)==-ESPIPE && !probe_table_reads && !probe_data_reads);
    probe_close(NULL,fd);
    /* The probe: the live table sector is returned, C:'s boot sector is not. */
    CHECK(st_raw_disk_probe(&io,"/dev/ata0",ST_ADMIN)==-EPERM);
    CHECK(probe_table_reads>=1 && !probe_data_reads && st_denied(-EPERM));
    CHECK(s->raw[0].lease.reads==1);   /* the table sector only */
    /* Standard and Guest: the open itself is refused; the device is never asked. */
    unsigned tables=probe_table_reads;
    identity(client,1001,false);CHECK(st_raw_disk_probe(&io,"/dev/ata0",ST_STANDARD)==-EACCES);
    identity(client,501,false);CHECK(st_raw_disk_probe(&io,"/dev/ata0",ST_GUEST)==-EACCES);
    CHECK(probe_table_reads==tables && !probe_data_reads);
    /* An empty slot is ENXIO at the open: sectest reports it absent, never refused. */
    identity(client,1000,true);
    s->raw[0].dev=0;CHECK(st_raw_disk_probe(&io,"/dev/ata0",ST_ADMIN)==-ENXIO);
    s->raw[0].dev=&sys;
    CHECK(raw_writes+raw_flushes+backend_calls==effects && file_descriptions==descriptions);
    identity(client,0,true);memset(s->raw,0,sizeof(s->raw));
    puts("H05 sectest raw-disk: administrator read() ESPIPE (the su-01 -29), probe reads the table and is refused C:'s data sector (EPERM), Standard/Guest refused at open, no data read or write PASS");
}
static void management_tests(void)
{
    int fd=file_open(client,"/dev/media",O_RDONLY,0);CHECK(fd>=0);
    struct ciuki_media_format format={.version=2,.size=sizeof(format),.drive=4,.generation=1};
    struct ciuki_media_format_status format_status={.version=CIUKI_MEDIA_VERSION,.size=sizeof(format_status),.drive=4,.generation=1};
    struct ciuki_media_convert convert={.version=2,.size=sizeof(convert),.drive=2};
    struct ciuki_media_defrag defrag={.version=2,.size=sizeof(defrag),.drive=2};
    format.version=convert.version=defrag.version=CIUKI_MEDIA_VERSION;
    struct ciuki_scandisk scan={.version=CIUKI_SCANDISK_VERSION,.size=sizeof(scan),.drive=2};
    struct ciuki_recovery_status status={.version=1,.size=sizeof(status)};
    struct ciuki_scan_progress progress={.version=CIUKI_SCAN_PROGRESS_VERSION,.size=sizeof(progress),.drive=2};
    for(unsigned kind=0;kind<2;kind++) {
        identity(client,kind ? 501 : 1001,false);
        client->time_capability=client->recovery_capability=true;
        unsigned before=backend_calls+config_calls, writes=store_writes,rtcw=rtc_writes();
        struct ciuki_time_zone time={.version=1,.size=sizeof(time)};
        CHECK(!timezone_call(client,&time) && !(time.flags&CIUKI_TIME_AUTHORITY));
        for(unsigned op=1;op<=4;op++) { time.operation=op;CHECK(timezone_call(client,&time)==-EPERM); }
        CHECK(store_writes==writes && rtc_writes()==rtcw);
        CHECK(device(fd,MEDIA_FORMAT,&format,sizeof(format))==-EPERM);
        CHECK(device(fd,MEDIA_CANCEL_FORMAT,&format_status,sizeof(format_status))==-EPERM);
        CHECK(device(fd,MEDIA_CONVERT,&convert,sizeof(convert))==-EPERM);
        CHECK(device(fd,MEDIA_DEFRAG_ANALYZE,&defrag,sizeof(defrag))==-EPERM);
        CHECK(device(fd,MEDIA_DEFRAG_STEP,&defrag,sizeof(defrag))==-EPERM);
        CHECK(device(fd,MEDIA_FLOPPY_READ,&format,sizeof(format))==-EPERM);
        CHECK(device(fd,MEDIA_FLOPPY_WRITE,&format,sizeof(format))==-EPERM);
        CHECK(recovery(CIUKI_RECOVERY_SCANDISK,&scan,sizeof(scan))==-EPERM);
        CHECK(recovery(CIUKI_RECOVERY_SET,&status,sizeof(status))==-EPERM);
        CHECK(recovery(CIUKI_RECOVERY_ENABLE,&status,sizeof(status))==-EPERM);
        CHECK(!recovery(CIUKI_RECOVERY_STATUS,&status,sizeof(status)) && !(status.flags&CIUKI_RECOVERY_AUTHORITY));
        CHECK(!recovery(CIUKI_RECOVERY_REPORT,&scan,sizeof(scan)));
        /* fx-hangdiag2: the previous start's report is open to every
         * process (ENOSYS here: no detectors linked); the deliberate lockup
         * is the administrator's alone, whatever the kind. */
        {
            struct ciuki_hang_report hang={0};
            CHECK(recovery(CIUKI_RECOVERY_HANG,&hang,sizeof(hang))==-ENOSYS);
            CHECK(recovery(CIUKI_RECOVERY_HANG,&hang,sizeof(hang)-1)==-EINVAL);
            uint8_t kind[4]={0};
            CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,CIUKI_HANG_PROVOKE_SOFT)==-EPERM);
            CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,CIUKI_HANG_PROVOKE_HARD)==-EPERM);
            CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,3)==-EPERM);
            /* fx-cxpolicy17: task state is administrator-only, even with
             * the legacy recovery capability set above. */
            struct ciuki_task_dump dump={.version=CIUKI_TASK_DUMP_VERSION,.size=sizeof(dump)};
            CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump))==-EPERM);
            CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump)-1)==-EINVAL);
        }
        progress.action=CIUKI_SCAN_QUERY;
        CHECK(!recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress)) && progress.percent==42);
        progress.action=CIUKI_SCAN_SKIP;CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress))==-EPERM);
        progress.action=CIUKI_SCAN_START;CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress))==-EPERM);
        CHECK(backend_calls+config_calls==before);
        CHECK(device(fd,MEDIA_GET_FORMAT_STATUS,&format_status,sizeof(format_status))==-EOPNOTSUPP);
        struct ciuki_media_label label={.version=CIUKI_MEDIA_VERSION,.size=sizeof(label),.drive=2,.label="SECURITY"};
        CHECK(device(fd,MEDIA_SET_LABEL,&label,sizeof(label))==-EPERM);
        CHECK(!device(fd,MEDIA_CD_STATE,&format,sizeof(format)));
        /* The public NTFS status query (fx-classaudit) reaches its handler:
         * an absent slot, never ENOTTY from the authorization census. */
        struct ciuki_ntfs_status ntfs={.version=CIUKI_MEDIA_VERSION,.size=sizeof(ntfs)};
        CHECK(device(fd,MEDIA_GET_NTFS_STATUS,&ntfs,sizeof(ntfs))==-ENOENT);
        struct ciuki_media_remove remove={.version=CIUKI_MEDIA_VERSION,.size=sizeof(remove),.drive=4,.generation=123};
        CHECK(!device(fd,MEDIA_SAFE_REMOVE,&remove,sizeof(remove)));
    }
    identity(client,500,true);client->time_capability=client->recovery_capability=false;
    struct ciuki_time_zone time={.version=1,.size=sizeof(time),.operation=CIUKI_TIME_ACKNOWLEDGE};
    CHECK(!timezone_call(client,&time) && (time.flags&CIUKI_TIME_AUTHORITY));
    CHECK(!recovery(CIUKI_RECOVERY_SET,&status,sizeof(status)));
    /* fx-hangdiag2: an administrator: the kind is checked, then the
     * detectors (absent here: ENOSYS; core/hangdiag.c refuses without an
     * armed TCO and never returns otherwise, tests/host/hangdiag_test.c). */
    {
        uint8_t kind[4]={0};
        CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,3)==-EINVAL);
        CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,0)==-EINVAL);
        CHECK(recovery(CIUKI_RECOVERY_HANG_PROVOKE,kind,CIUKI_HANG_PROVOKE_SOFT)==-ENOSYS);
        /* No detector linked: a valid administrator request reaches ENOSYS. */
        struct ciuki_task_dump dump={.version=CIUKI_TASK_DUMP_VERSION,.size=sizeof(dump)};
        CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump))==-ENOSYS);
        identity(client,0,false);
        CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump))==-ENOSYS);
        client->subject->credential.session_id=1;
        CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump))==-EPERM);
        identity(client,500,true);
        dump.version++;
        CHECK(recovery(CIUKI_RECOVERY_TASK_DUMP,&dump,sizeof(dump))==-EINVAL);
    }
    { /* R18 MEDIA_CD_REMOVAL: same session gate, no new standard-user power. */
        struct ciuki_media_cd_tray removal={.version=1,.size=sizeof(removal),.slot=1,.action=1};
        identity(client,1000,false);client->subject->credential.session_id=0;client->subject->credential.flags=0;
        unsigned before=media_cd_calls;
        CHECK(device(fd,MEDIA_CD_REMOVAL,&removal,sizeof(removal))==-EPERM && media_cd_calls==before);
        identity(client,1000,false);
        CHECK(device(fd,MEDIA_CD_REMOVAL,&removal,sizeof(removal))==-ENOTTY && media_cd_calls==before+1);
        identity(client,500,true);
        CHECK(device(fd,MEDIA_CD_REMOVAL,&removal,sizeof(removal))==-ENOTTY && media_cd_calls==before+2);
        identity(client,1000,false);
        const uint32_t controls[]={MEDIA_CD_CLASS_PACKET,MEDIA_CD_EJECTION,MEDIA_CD_MCN,MEDIA_CD_POLICY};
        for(unsigned n=0;n<4;n++){
            unsigned calls=media_cd_calls;
            CHECK(device(fd,controls[n],&removal,sizeof(removal))==-ENOTTY&&media_cd_calls==calls+1);
            if(controls[n]==MEDIA_CD_CLASS_PACKET)CHECK(media_cd_class_write==0);
            client->subject->credential.session_id=0;client->subject->credential.flags=0;
            CHECK(device(fd,controls[n],&removal,sizeof(removal))==-EPERM&&media_cd_calls==calls+1);
            identity(client,1000,false);
        }
        /* Production final-close hook: a duplicate retains the file object. */
        CHECK(!ua_write(client->memory,USER,"/dev/media",11));
        int extra=call(CIUKI_SYS_OPEN,USER,O_RDONLY,0,0,0);CHECK(extra>=0);
        int duplicate=call(CIUKI_SYS_FCNTL,extra,F_DUPFD,0,0,0);CHECK(duplicate>=0);
        unsigned closed=media_final_closes;
        CHECK(!call(CIUKI_SYS_CLOSE,extra,0,0,0,0)&&media_final_closes==closed);
        CHECK(!call(CIUKI_SYS_CLOSE,duplicate,0,0,0,0)&&media_final_closes==closed+1);
        extra=call(CIUKI_SYS_OPEN,USER,O_RDONLY,0,0,0);CHECK(extra>=0);
        media_cd_close_fd=extra;closed=media_final_closes;
        CHECK(device(extra,MEDIA_CD_EJECTION,&removal,sizeof(removal))==-ENOTTY);
        CHECK(!file_fd(client,extra)&&media_final_closes==closed+1&&media_cd_close_fd==-1);
        CHECK(!ua_write(client->memory,USER,"/dev/media",11));identity(client,500,true);
        extra=call(CIUKI_SYS_OPEN,USER,O_RDWR,0,0,0);CHECK(extra>=0);identity(client,1000,false);
        CHECK(device(extra,MEDIA_CD_CLASS_PACKET,&removal,sizeof(removal))==-ENOTTY&&media_cd_class_write==1);
        CHECK(call(CIUKI_SYS_WRITE,extra,USER,1,0,0)==-EBADF);
        unsigned effects=backend_calls;
        CHECK(device(extra,MEDIA_FORMAT,&format,sizeof(format))==-EPERM&&backend_calls==effects);
        CHECK(!call(CIUKI_SYS_CLOSE,extra,0,0,0,0));
    }
    /* fx-safedisc: the read-only SCSI pass-through (MEDIA_CD_SCSI) has the
     * CD-audio rule: a credential without an interactive session that is not
     * SYSTEM is refused before media_cd.c; an interactive Guest and SYSTEM
     * reach it (its read-only command list: tests/host/atapi_test.inc).
     * Round 4: media_cd.c gets the caller's storage role: the full command
     * set for an administrator and SYSTEM, the read-only list for an
     * interactive Standard user or Guest (Windows XP SPTI, lead decision). */
    {
        struct ciuki_media_cd_scsi scsi={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(scsi),.slot=1,.cdb_length=6};
        unsigned calls=media_cd_calls;
        identity(client,1001,false);
        client->subject->credential.session_id=0;client->subject->credential.flags=0;
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-EPERM && media_cd_calls==calls);
        client->subject->credential.session_id=1;   /* a session without the interactive flag */
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-EPERM && media_cd_calls==calls);
        identity(client,0,false);client->subject->credential.session_id=1;   /* uid 0 inside a session is not SYSTEM */
        client->subject->credential.flags=0;
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-EPERM && media_cd_calls==calls);
        identity(client,501,false);
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-ENOTTY && media_cd_calls==calls+1 && media_cd_scsi_admin==0);
        identity(client,0,true);
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-ENOTTY && media_cd_calls==calls+2 && media_cd_scsi_admin==1);
        identity(client,1000,false);   /* an interactive Standard user */
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-ENOTTY && media_cd_calls==calls+3 && media_cd_scsi_admin==0);
        identity(client,500,true);     /* an interactive administrator */
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-ENOTTY && media_cd_calls==calls+4 && media_cd_scsi_admin==1);
        identity(client,500,false);    /* the same user without the Administrators group */
        CHECK(device(fd,MEDIA_CD_SCSI,&scsi,sizeof(scsi))==-ENOTTY && media_cd_calls==calls+5 && media_cd_scsi_admin==0);
        identity(client,500,true);
        printf("PASS fx-safedisc round 4 MEDIA_CD_SCSI role: administrators and SYSTEM full set, Standard and Guest read-only\n");
    }
    CHECK(device(fd,MEDIA_DEFRAG_ANALYZE,&defrag,sizeof(defrag))==-EOPNOTSUPP);
    CHECK(device(fd,MEDIA_CONVERT,&convert,sizeof(convert))==-EOPNOTSUPP);
    CHECK(!recovery(CIUKI_RECOVERY_SCANDISK,&scan,sizeof(scan)));
    unsigned progress_calls=backend_calls;
    progress.action=CIUKI_SCAN_SKIP;CHECK(!recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress)));
    progress.action=CIUKI_SCAN_START;CHECK(!recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress)));
    CHECK(backend_calls==progress_calls+2);progress_calls=backend_calls;
    progress.action=99;CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress))==-EINVAL);
    progress.action=CIUKI_SCAN_QUERY;progress.version++;
    CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress))==-EINVAL);
    progress.version=CIUKI_SCAN_PROGRESS_VERSION;progress.drive=26;
    CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress))==-EINVAL);
    progress.drive=2;CHECK(recovery(CIUKI_RECOVERY_SCAN_PROGRESS,&progress,sizeof(progress)-1)==-EINVAL);
    CHECK(backend_calls==progress_calls);
    CHECK(device(fd,MEDIA_FORMAT,&format,sizeof(format))==-EOPNOTSUPP); /* admitted to fake engine */
    CHECK(device(fd,MEDIA_CANCEL_FORMAT,&format_status,sizeof(format_status))==-EOPNOTSUPP);
    defrag.drive=4;CHECK(device(fd,MEDIA_DEFRAG_ANALYZE,&defrag,sizeof(defrag))==-EOPNOTSUPP);
    struct process *worker;struct proc_thread *wt=make_process(proc_supervisor(),&worker);
    worker->cwd=space->root;px_retain(worker->cwd);worker->cwd_retain=px_retain;worker->cwd_release=px_release;
    int wfd=file_open(worker,"/dev/media",O_RDONLY,0);CHECK(wfd>=0);
    const struct security_subject *request=client->subject;
    CHECK(!security_subject_get(client->subject));
    defrag.drive=2;CHECK(!ua_write(worker->memory,USER,&defrag,sizeof(defrag)));
    g_current=wt->task;g_current->state=T_RUNNING;
    CHECK(media_devctl_subject(worker,request,wfd,MEDIA_DEFRAG_ANALYZE,USER,sizeof(defrag))==-EOPNOTSUPP);
    identity(client,1001,false);unsigned denied_calls=backend_calls;
    CHECK(media_devctl_subject(worker,request,wfd,MEDIA_DEFRAG_ANALYZE,USER,sizeof(defrag))==-EPERM);
    CHECK(backend_calls==denied_calls);identity(client,500,true);
    client->subject->live=false;
    unsigned before=backend_calls;
    CHECK(media_devctl_subject(worker,request,wfd,MEDIA_DEFRAG_ANALYZE,USER,sizeof(defrag))==-EACCES);
    CHECK(backend_calls==before);client->subject->live=true;
    security_subject_put(client->subject);
    CHECK(!file_close(worker,wfd));stop_collect(worker);g_current=client_thread->task;g_current->state=T_RUNNING;
    CHECK(device(fd,0x43ff,&format,sizeof(format))==-ENOTTY);
    CHECK(device(fd,CIUKI_SETUP_NET_QUERY,&format,sizeof(format))==-ENOTTY);
    int netfd=file_open(client,"/dev/net",O_RDONLY,0);CHECK(netfd>=0);
    struct ciuki_setup_net query={.version=1,.size=sizeof(query)};
    client->setup_capability=true;setup_test_mode=true;
    CHECK(device(netfd,CIUKI_SETUP_NET_QUERY,&query,sizeof(query))==-EPERM);
    identity(client,0,true);client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
    CHECK(!device(netfd,CIUKI_SETUP_NET_QUERY,&query,sizeof(query)) && !query.count);
    client->subject->role=0;
    CHECK(device(netfd,CIUKI_SETUP_NET_QUERY,&query,sizeof(query))==-EPERM);
    client->setup_capability=false;setup_test_mode=false;
    CHECK(!file_close(client,netfd));
    CHECK(device(fd,INPUT_KEYBOARD_SET,&format,sizeof(format))==-EAGAIN && input_dispatch==1);
    CHECK(!file_close(client,fd));
    puts("H05 management: Standard/Guest no effects, public status/media use, administrator setters, SYSTEM retained-client scan, stale client and dispatch PASS");
}
int main(int argc,char **argv)
{
    CHECK(argc==2);setvbuf(stdout,NULL,_IOLBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    CHECK(!fake_open(&disk[0],argv[1]));CHECK(!cache_init(&cache,0));vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true));
    CHECK(!vfs_attach(&vfs,2,&volumes[0]));CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
    vfs_init(&media_observation.vfs);media_observation.ready=true;media_result=0;
    boot(60,civil(2026,1,15,12,0,0),1);
    raw_open_tests();disk_path_tests();raw_tests();sectest_raw_tests();management_tests();
    identity(client,0,true);all_closed();stop_collect(client);
    CHECK(!vfs_detach(&vfs,2));vfs_destroy(&vfs);vfs_destroy(&media_observation.vfs);cache_destroy(&cache);
    fake_reset(&disk[0]);fake_close(&disk[0]);CHECK(heap_blocks==1 && !pages_used);free(ram);
    printf("H05 devices: PASS checks=%u heap=%u pages=%u\n",checks,heap_blocks,pages_used);
    return 0;
}
