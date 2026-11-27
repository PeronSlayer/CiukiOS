/* fx-diskmgmt: the real libdisk, lease, table scanner and FAT formatter on
 * file-backed media with a mounted C:. No device files or guest execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <time.h>
#include <ciuki/storage.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include "fake.h"
#include "pagefile.h"
#include "../../../apps/systools/diskmgmt.h"
static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"diskmgmt:%d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define OK(x) do { int e_=(x);checks++;if(e_) { fprintf(stderr,"diskmgmt:%d: %s => %d (%s, errno %d)\n",__LINE__,#x,e_,disk_last_error()->what,disk_last_error()->err);exit(1); } } while(0)
struct ciuki_boot_info g_boot;
const uint8_t disk_stub_mbr_code[440]={1},disk_canonical_mbr_code[440]={2};
void klog(const char *f,...) { (void)f; }
static struct storage *store;
static struct fake media;
static struct storage_caller caller={.pid=77,.administrator=true};
static unsigned slot;
static void device_barrier(bool,uint64_t);
static bool watch_publication,format_completed,type_write_attempted;
static unsigned premature_rescans;
static int open_disk(void *c,unsigned disk,bool write)
{ (void)c;(void)write;return disk==slot ? storage_disk_open(store,disk,&caller) : -ENXIO; }
static void close_disk(void *c,int h) { (void)c;(void)h; }
static int read_disk(void *c,int h,void *buf,uint32_t n,uint64_t at)
{ (void)c;(void)h;return storage_disk_io(store,slot,&caller,false,at,buf,n); }
static int write_disk(void *c,int h,const void *buf,uint32_t n,uint64_t at)
{
    (void)c;(void)h;if(watch_publication && !at)type_write_attempted=true;
    return storage_disk_io(store,slot,&caller,true,at,(void *)buf,n);
}
static int control(void *c,int h,uint32_t op,void *r,uint32_t n)
{
    (void)c;(void)h;int e=storage_disk_control(store,slot,&caller,op,r,n);
    if(!e && op==DISK_PARTITION_FORMAT) {
        format_completed=true;device_barrier(false,UINT64_MAX);
    }
    /* Schedule the rival in the actual release/reacquire gap if one exists.
     * The old implementation lets it mount FAT32 under the old FAT16 type,
     * making its later type commit fail the mounted-volume guard. */
    if(!e && op==DISK_LEASE_RELEASE && watch_publication && format_completed && !type_write_attempted) {
        struct storage_caller rival={.pid=88,.administrator=true};
        struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
        struct ciuki_disk_rescan scan={.version=CIUKI_DISK_VERSION,.size=sizeof(scan),.start=262144,.sectors=131072};
        struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
        OK(storage_disk_control(store,slot,&rival,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
        OK(storage_disk_control(store,slot,&rival,DISK_PARTITION_RESCAN,&scan,sizeof(scan)));
        CHECK(store->vfs.volumes[4]);premature_rescans++;
        OK(storage_disk_control(store,slot,&rival,DISK_LEASE_RELEASE,&q,sizeof(q)));
    }
    return e;
}
static const struct disk_backend backend={.open=open_disk,.close=close_disk,.pread=read_disk,.pwrite=write_disk,.devctl=control};
const struct disk_backend *disk_native_backend(void) { return &backend; }
static struct pt_table *table;
static uint8_t original[512];
static void preserved(void)
{
    uint8_t b[512];OK(fake_raw_read(&media,0,b));CHECK(!memcmp(b,original,462));
    for(unsigned i=0;i<media.events;i++) if(media.trace[i].kind=='W' || media.trace[i].kind=='P')
        CHECK(media.trace[i].lba<2048 || media.trace[i].lba>=133120);
}
static void primary(void)
{
    OK(pt_read(slot,table));table->large=true;
    OK(pt_create(table,PT_PRIMARY,262144,131072));table->sector[0][466]=0x0c;
    OK(pt_commit(table));preserved();
}
/* pt_format exercises DISK_PARTITION_FORMAT; pt_rescan exercises
 * DISK_PARTITION_RESCAN through the production kernel dispatcher. */
static void safety(void)
{
    OK(pt_read(0,table));CHECK(pt_create(table,PT_PRIMARY,130000,131072)<0);
    OK(pt_read(0,table));OK(pt_delete(table,1));unsigned writes=media.writes;
    CHECK(pt_commit(table)<0 && media.writes==writes);preserved();
    OK(pt_read(0,table));CHECK(pt_format(table,2048,131072,32,CIUKI_FORMAT_QUICK,"BAD")<0);
    CHECK(media.writes==writes);
    OK(pt_read(0,table));OK(pt_active(table,2));CHECK(pt_commit(table)<0 && media.writes==writes);
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    caller.administrator=false;
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EPERM);
    CHECK(storage_disk_open(store,0,&caller)==-EACCES);
    uint8_t b[512];CHECK(storage_disk_io(store,0,&caller,false,2048*512,b,512)==-EPERM);
    caller.pid=78; /* Guest has no administrator membership either. */
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EPERM);
    caller.pid=77;caller.administrator=true;
    CHECK(storage_disk_io(store,0,&caller,false,2048*512,b,512)==-EPERM);
    OK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    memset(b,0,sizeof(b));CHECK(storage_disk_io(store,0,&caller,true,300000*512,b,512)<0);
    struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
    OK(storage_disk_control(store,0,&caller,DISK_LEASE_RELEASE,&q,sizeof(q)));
    OK(pt_read(0,table));CHECK(pt_create(table,PT_PRIMARY,DISK_LBA28-1,131072)<0);
}
static void logical(void)
{
    OK(pt_read(0,table));OK(pt_create(table,PT_EXTENDED,524288,1048576));OK(pt_commit(table));
    OK(pt_read(0,table));table->large=true;OK(pt_create(table,PT_LOGICAL,526336,131072));table->sector[1][450]=0x0c;OK(pt_commit(table));
    OK(pt_read(0,table));table->large=true;OK(pt_create(table,PT_LOGICAL,660000,131072));table->sector[2][450]=0x0c;OK(pt_commit(table));
    OK(pt_read(0,table));OK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES"));
    OK(pt_read(0,table));unsigned reads=media.reads;OK(pt_format(table,526336,131072,32,0,"LOGICAL"));CHECK(media.reads-reads>=131072);
    struct dm_snapshot *s=calloc(1,sizeof(*s));CHECK(s);OK(dm_collect(s,NULL));
    unsigned primary_free=0,logical_free=0,system=0;
    for(unsigned i=0;i<s->count;i++) { struct dm_region *r=&s->region[i];if(r->free) { if(r->logical)logical_free++;else primary_free++; } if(r->system) { system++;CHECK(r->mounted && r->letter=='C'); } }
    CHECK(primary_free && logical_free && system==1);free(s);
    char letter;OK(pt_rescan(0,262144,131072,&letter));CHECK(letter>='D' && store->vfs.volumes[2]);
    unsigned drive=(unsigned)(letter-'A');CHECK(store->vfs.volumes[drive]);
    OK(vfs_detach(&store->vfs,drive));memset(&store->volumes[drive],0,sizeof(store->volumes[drive]));preserved();
}
static void cut_primary(void)
{
    /* Restore the original table between cases; every write/flush boundary
     * under immediate/reordered/partial volatile-cache persistence. */
    fake_reset(&media);
    for(unsigned mode=0;mode<4;mode++) {
        media.reorder=mode!=3;media.cut_mode=mode;primary();unsigned events=media.events;fake_reset(&media);
        for(unsigned cut=1;cut<=events;cut++) {
            media.reorder=mode!=3;media.cut_mode=mode;media.cut_at=cut;
            OK(pt_read(0,table));table->large=true;OK(pt_create(table,PT_PRIMARY,262144,131072));table->sector[0][466]=0x0c;
            CHECK(pt_commit(table)<0);fake_power_loss(&media);preserved();
            struct partition_table t;OK(partition_scan(&media.dev,&t));CHECK(t.count==1 || t.count==2);
            fake_reset(&media);
        }
    }
    primary();
    OK(pt_read(0,table));media.fail_write_call=media.writes+1;OK(pt_delete(table,2));unsigned writes=media.writes;
    CHECK(pt_commit(table)<0 && media.writes==writes+1);media.fail_write_call=0;preserved();
    OK(pt_read(0,table));CHECK(table->sector[0][466]==0x0c);
}
static void logical_parent(void)
{
    OK(pt_read(0,table));OK(pt_create(table,PT_EXTENDED,524288,1048576));OK(pt_commit(table));
    OK(pt_read(0,table));OK(pt_create(table,PT_LOGICAL,526336,131072));table->sector[1][450]=0x0c;OK(pt_commit(table));
}
static int append_logical(void)
{
    OK(pt_read(0,table));OK(pt_create(table,PT_LOGICAL,660000,131072));table->sector[2][450]=0x0c;
    return pt_commit(table);
}
static void cut_logical(void)
{
    fake_reset(&media);
    for(unsigned mode=0;mode<4;mode++) {
        media.reorder=mode!=3;media.cut_mode=mode;primary();logical_parent();
        unsigned before=media.events;OK(append_logical());unsigned events=media.events-before;fake_reset(&media);
        for(unsigned cut=1;cut<=events;cut++) {
            media.reorder=mode!=3;media.cut_mode=mode;primary();logical_parent();
            media.cut_at=media.events+cut;CHECK(append_logical()<0);fake_power_loss(&media);preserved();
            struct partition_table t;OK(partition_scan(&media.dev,&t));CHECK(t.count==3 || t.count==4);
            fake_reset(&media);
        }
    }
    primary();
}
static void model_and_failures(void)
{
    /* DISK_PARTITION_INFO returns metadata of an exact extent, not data. */
    char label[12];unsigned family=0,written=media.writes;
    OK(pt_info(0,262144,131072,&family,label));CHECK(family==32 && !strcmp(label,"GAMES") && media.writes==written);
    CHECK(pt_info(0,262145,131072,&family,label)==-EINVAL);
    caller.administrator=false;CHECK(pt_info(0,262144,131072,&family,label)==-EACCES);
    struct ciuki_disk_format denied={.version=CIUKI_DISK_VERSION,.size=sizeof(denied),.start=262144,.sectors=131072};
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_INFO,&denied,sizeof(denied))==-EPERM);
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_FORMAT,&denied,sizeof(denied))==-EPERM);
    struct ciuki_disk_rescan rescan={.version=CIUKI_DISK_VERSION,.size=sizeof(rescan),.start=262144,.sectors=131072};
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_RESCAN,&rescan,sizeof(rescan))==-EPERM);
    caller.administrator=true;
    struct dm_request q={.op=DM_FORMAT,.region={.disk=0,.number=6,.start=660000,.sectors=131072,.filesystem=32},.flags=CIUKI_FORMAT_QUICK};
    strcpy(q.label,"TEMP");OK(pt_read(0,table));q.identity=table->id;
    char letter=0;int restart=0;
    CHECK(dm_execute(&q,0,&letter,&restart)==-EPERM);
    OK(dm_execute(&q,1,&letter,&restart));CHECK(!restart && letter>='D');
    q.op=DM_DELETE;OK(dm_execute(&q,1,&letter,&restart));
    CHECK(dm_execute(&q,1,&letter,&restart)==-EAGAIN); /* stale selection */
    OK(pt_read(0,table));unsigned writes=media.writes;media.fail_write_call=writes+1;
    CHECK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES")<0);media.fail_write_call=0;
    CHECK(media.writes==writes+1);preserved();
    OK(pt_read(0,table));media.fail_flush_call=media.flush_calls+1;
    CHECK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES")<0);media.fail_flush_call=0;preserved();
    OK(pt_read(0,table));OK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES"));
    /* Allocation failure must leave the data and page accounting intact. */
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    OK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    for(unsigned fail=1;fail<=3;fail++) {
        unsigned pages=fs_host_memory_live();writes=media.writes;fs_host_page_fail=fail;
        struct ciuki_disk_format f={.version=CIUKI_DISK_VERSION,.size=sizeof(f),.start=262144,.sectors=131072,.filesystem=32,.flags=CIUKI_FORMAT_QUICK};
        CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_FORMAT,&f,sizeof(f))==-ENOMEM);
        CHECK(media.writes==writes && fs_host_memory_live()==pages);fs_host_page_fail=0;
    }
    struct ciuki_disk_request release={.version=CIUKI_DISK_VERSION,.size=sizeof(release)};
    OK(storage_disk_control(store,0,&caller,DISK_LEASE_RELEASE,&release,sizeof(release)));
    struct storage_volume *v=&store->volumes[4];
    struct partition p={.start=262144,.count=131072,.type=0x0c};
    OK(blkpart_init(&v->part,&media.dev,&p));v->io=v->part.block;v->present=true;v->disk=0;v->partition=2;v->drive=4;
    struct ciuki_media_format f={.version=CIUKI_MEDIA_VERSION,.size=sizeof(f),.drive=4};
    OK(pt_format_drive(4,false,&f));CHECK(f.filesystem==32 && f.sectors==131072);
    f.flags=CIUKI_FORMAT_QUICK;strcpy(f.label,"GAMES");OK(pt_format_drive(4,true,&f));CHECK(store->vfs.volumes[4]);
    OK(vfs_detach(&store->vfs,4));
    memset(v,0,sizeof(*v));
}
/* Pause the actual device call after validation, while namespace is free. */
static pthread_mutex_t barrier_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t barrier_cond=PTHREAD_COND_INITIALIZER;
static bool barrier_armed,barrier_entered,barrier_released,barrier_write;
static uint64_t barrier_lba;
static int (*device_read)(struct blkdev *,uint64_t,uint32_t,void *);
static int (*device_write)(struct blkdev *,uint64_t,uint32_t,const void *);
static void device_barrier(bool write,uint64_t lba)
{
    pthread_mutex_lock(&barrier_lock);
    if(barrier_armed && write==barrier_write && lba==barrier_lba) {
        barrier_armed=false;barrier_entered=true;pthread_cond_broadcast(&barrier_cond);
        while(!barrier_released)pthread_cond_wait(&barrier_cond,&barrier_lock);
    }
    pthread_mutex_unlock(&barrier_lock);
}
static int paused_read(struct blkdev *d,uint64_t l,uint32_t n,void *b)
{ device_barrier(false,l);return device_read(d,l,n,b); }
static int paused_write(struct blkdev *d,uint64_t l,uint32_t n,const void *b)
{ device_barrier(true,l);return device_write(d,l,n,b); }
struct editor_job { bool deletion,mount; uint8_t mbr[512]; int result; };
static void *editor_worker(void *arg)
{
    struct editor_job *j=arg;
    struct ciuki_disk_format f={.version=CIUKI_DISK_VERSION,.size=sizeof(f),.start=262144,.sectors=131072,.filesystem=32,.label="GAMES"};
    j->result=j->mount ? storage_ntfs_mount(store,0) : j->deletion ?
        storage_disk_io(store,0,&caller,true,0,j->mbr,512) :
        storage_disk_control(store,0,&caller,DISK_PARTITION_FORMAT,&f,sizeof(f));
    return 0;
}
static void race_exclusion(void)
{
    device_read=media.dev.read;device_write=media.dev.write;
    media.dev.read=paused_read;media.dev.write=paused_write;
    store->raw[3].dev=&media.dev;
    for(unsigned deletion=0;deletion<2;deletion++) for(unsigned fail=0;fail<2;fail++) {
        uint8_t before[512];OK(fake_raw_read(&media,0,before));
        struct partition p={.start=262144,.count=131072,.type=7};
        struct storage_ntfs *nt=&store->ntfs[0];memset(nt,0,sizeof(*nt));
        OK(blkpart_init(&nt->part,&media.dev,&p));nt->present=true;nt->disk=0;nt->drive=5;nt->io.capacity=p.count;
        struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
        OK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
        struct editor_job j={.deletion=deletion};memcpy(j.mbr,before,512);memset(j.mbr+462,0,16);
        barrier_armed=true;barrier_entered=barrier_released=false;barrier_write=deletion;barrier_lba=deletion ? 0 : p.start;
        if(fail)media.fail_write_call=media.writes+1;
        pthread_t thread;CHECK(!pthread_create(&thread,0,editor_worker,&j));
        pthread_mutex_lock(&barrier_lock);
        struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);deadline.tv_sec+=10;
        while(!barrier_entered)CHECK(!pthread_cond_timedwait(&barrier_cond,&barrier_lock,&deadline));
        pthread_mutex_unlock(&barrier_lock);
        unsigned writes=media.writes;
        struct storage_caller rival={.pid=88,.administrator=true};
        CHECK(storage_disk_control(store,3,&rival,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EBUSY);
        CHECK(storage_disk_control(store,3,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EBUSY);
        CHECK(storage_ntfs_mount(store,0)==-FS_EBUSY && !nt->ro.mounted);
        CHECK(media.writes==writes);
        pthread_mutex_lock(&barrier_lock);barrier_released=true;pthread_cond_broadcast(&barrier_cond);pthread_mutex_unlock(&barrier_lock);
        CHECK(!pthread_join(thread,0));CHECK(fail ? j.result<0 : deletion ? j.result==512 : j.result==0);
        media.fail_write_call=0;
        /* Exclusion survives completion and failure until explicit release. */
        CHECK(storage_ntfs_mount(store,0)==(deletion ? -FS_EINVAL : -FS_EBUSY));
        struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
        OK(storage_disk_control(store,0,&caller,DISK_LEASE_RELEASE,&q,sizeof(q)));
        CHECK(storage_disk_control(store,3,&rival,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==0);
        OK(storage_disk_control(store,3,&rival,DISK_LEASE_RELEASE,&q,sizeof(q)));
        /* Invalid NTFS on this FAT extent may fail, but the lease gate is gone. */
        if(nt->present)CHECK(storage_ntfs_mount(store,0)!=-FS_EBUSY);
        memset(nt,0,sizeof(*nt));OK(fake_raw_write(&media,0,before));
    }
    /* Conversely, a mount preparing first excludes acquisition until its
     * unlocked parser completes, even before ro.mounted becomes true. */
    struct storage_ntfs *nt=&store->ntfs[0];memset(nt,0,sizeof(*nt));
    struct partition p={.start=262144,.count=131072,.type=7};
    OK(blkpart_init(&nt->part,&media.dev,&p));nt->present=true;nt->disk=0;nt->drive=5;
    nt->io=(struct blkdev){.read=paused_read,.capacity=p.count,.sector_size=512,.ctx=&media};
    barrier_armed=true;barrier_entered=barrier_released=false;barrier_write=false;barrier_lba=0;
    struct editor_job j={.mount=true};pthread_t thread;CHECK(!pthread_create(&thread,0,editor_worker,&j));
    pthread_mutex_lock(&barrier_lock);struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);deadline.tv_sec+=10;
    while(!barrier_entered)CHECK(!pthread_cond_timedwait(&barrier_cond,&barrier_lock,&deadline));
    pthread_mutex_unlock(&barrier_lock);
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    CHECK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EBUSY);
    CHECK(storage_disk_control(store,3,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EBUSY);
    pthread_mutex_lock(&barrier_lock);barrier_released=true;pthread_cond_broadcast(&barrier_cond);pthread_mutex_unlock(&barrier_lock);
    CHECK(!pthread_join(thread,0));CHECK(!nt->mounting && j.result<0);memset(nt,0,sizeof(*nt));
    media.dev.read=device_read;media.dev.write=device_write;store->raw[3].dev=0;
}
static void *format_worker(void *arg)
{
    int *result=arg;*result=pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES");return 0;
}
static void format_publication_exclusion(void)
{
    /* Stop after the real formatter returns, before libdisk's type commit.
     * A competing caller must not attach the complete FAT32 BPB under the
     * obsolete FAT16 table entry, even though kernel I/O is now idle. */
    for(unsigned fail=0;fail<2;fail++) {
        uint8_t b[512];OK(fake_raw_read(&media,0,b));b[450]=0x0e;OK(fake_raw_write(&media,0,b));
        OK(pt_read(1,table));
        watch_publication=true;format_completed=type_write_attempted=false;premature_rescans=0;
        barrier_armed=true;barrier_entered=barrier_released=false;barrier_write=false;barrier_lba=UINT64_MAX;
        int result=0;pthread_t thread;CHECK(!pthread_create(&thread,0,format_worker,&result));
        pthread_mutex_lock(&barrier_lock);struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);deadline.tv_sec+=10;
        while(!barrier_entered)CHECK(!pthread_cond_timedwait(&barrier_cond,&barrier_lock,&deadline));
        pthread_mutex_unlock(&barrier_lock);
        unsigned reads=media.reads,writes=media.writes;
        struct storage_caller rival={.pid=88,.administrator=true};
        struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
        struct ciuki_disk_rescan scan={.version=CIUKI_DISK_VERSION,.size=sizeof(scan),.start=262144,.sectors=131072};
        CHECK(store->raw[1].lease.holder==caller.pid && !store->raw[1].lease.io_active);
        CHECK(storage_disk_control(store,1,&rival,DISK_PARTITION_ACQUIRE,&info,sizeof(info))==-EBUSY);
        CHECK(storage_disk_control(store,1,&rival,DISK_PARTITION_RESCAN,&scan,sizeof(scan))==-EACCES);
        CHECK(!store->vfs.volumes[4] && media.reads==reads && media.writes==writes);
        OK(fake_raw_read(&media,0,b));CHECK(b[450]==0x0e);
        if(fail)media.fail_write_call=media.writes+1;
        pthread_mutex_lock(&barrier_lock);barrier_released=true;pthread_cond_broadcast(&barrier_cond);pthread_mutex_unlock(&barrier_lock);
        CHECK(!pthread_join(thread,0));CHECK(fail ? result<0 : result==0);media.fail_write_call=0;
        CHECK(!premature_rescans && type_write_attempted);watch_publication=false;
        OK(fake_raw_read(&media,0,b));CHECK(b[450]==(fail ? 0x0e : 0x0c));
        /* Both paths release the one session; a new caller can rescan. */
        OK(storage_disk_control(store,1,&rival,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
        if(!fail) {
            OK(storage_disk_control(store,1,&rival,DISK_PARTITION_RESCAN,&scan,sizeof(scan)));
            CHECK(store->vfs.volumes[4]);
            OK(vfs_detach(&store->vfs,4));
        }
        struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
        OK(storage_disk_control(store,1,&rival,DISK_LEASE_RELEASE,&q,sizeof(q)));
    }
    printf("PASS format/type publication barrier: competing rescan excluded until commit and cleanup, success and failed type write\n");
}
static int persisted_delete_error(struct blkdev *d,uint64_t l,uint32_t n,const void *b)
{
    int e=device_write(d,l,n,b);return !e && !l ? -FS_EIO : e;
}
static void retain_fat(unsigned drive,unsigned ordinal,uint32_t start)
{
    struct storage_volume *v=&store->volumes[drive];
    struct partition p={.start=start,.count=131072,.type=0x0c};
    OK(blkpart_init(&v->part,&media.dev,&p));
    v->present=true;v->disk=slot;v->drive=drive;v->partition=ordinal;
    v->io=v->part.block;v->fat.type=32;
}
static void deleted_fat(void)
{
    /* C: stays mounted; D: is deleted in front of retained E: and F:.
     * A failed write can leave either table, so neither shifted identity
     * can safely keep its old ordinal. Test success and both EIO outcomes. */
    const uint32_t starts[]={262144,526336,1048576};
    for(unsigned mode=0;mode<3;mode++) {
        storage_destroy(store);OK(storage_setup(store,0));slot=0;
        OK(fake_raw_write(&media,0,original));OK(storage_add_disk(store,0,&media.dev));
        CHECK(store->vfs.volumes[2]);
        uint8_t b[512];memcpy(b,original,512);
        for(unsigned i=0;i<3;i++) {
            uint8_t *p=b+462+16*i;memset(p,0,16);p[4]=0x0c;
            fs_wr32(p+8,starts[i]);fs_wr32(p+12,131072);
        }
        OK(fake_raw_write(&media,0,b));
        for(unsigned i=0;i<3;i++) {
            retain_fat(3+i,2+i,starts[i]);
            OK(cache_read(&store->cache,&store->volumes[3+i].io,0,b));
        }
        struct ciuki_media_format f={.version=CIUKI_MEDIA_VERSION,.size=sizeof(f),.drive=3};
        OK(pt_format_drive(3,false,&f));
        OK(pt_read(0,table));OK(pt_delete(table,2));
        unsigned writes=media.writes,events=media.events;
        device_write=media.dev.write;
        if(mode==1)media.fail_write_call=writes+1;
        if(mode==2)media.dev.write=persisted_delete_error;
        int e=pt_commit(table);CHECK(mode ? e<0 : e==0);
        media.dev.write=device_write;media.fail_write_call=0;
        OK(fake_raw_read(&media,0,b));CHECK(b[466]==(mode==1 ? 0x0c : 0));
        CHECK(!store->volumes[3].present);
        for(unsigned d=3;d<6;d++) {
            struct storage_volume *v=&store->volumes[d];
            if(!mode && d>3) {
                CHECK(v->present && v->partition==d-2 && v->part.start==starts[d-3]);
                OK(pt_format_drive(d,false,&f));
            } else {
                CHECK(!v->present && !v->part.parent);
                for(unsigned i=0;i<CACHE_DEVICES;i++)CHECK(store->cache.devices[i].dev!=&v->io);
                CHECK(pt_format_drive(d,false,&f)==-ENOENT);
                f.flags=CIUKI_FORMAT_QUICK;strcpy(f.label,"WRONG");
                CHECK(pt_format_drive(d,true,&f)==-ENOENT);
            }
        }
        CHECK(media.writes==writes+1);
        for(unsigned i=events;i<media.events;i++) if(media.trace[i].kind=='W' || media.trace[i].kind=='P')
            CHECK(media.trace[i].lba==0);
        CHECK(store->vfs.volumes[2] && store->volumes[2].partition==1);
    }
    printf("PASS FAT deletion/FORMAT identity: mounted C:, deleted D:, retained E:/F:; success reindexes, pre-persistence and persisted EIO invalidate deleted/shifted letters and caches, no data writes\n");
}
static void hash_extent(uint32_t start,uint8_t out[32])
{
    struct disk_sha256 sha;disk_sha256_init(&sha);
    for(unsigned i=0;i<131072;i++) {
        uint8_t b[512];OK(fake_raw_read(&media,start+i,b));disk_sha256_update(&sha,b,512);
    }
    disk_sha256_final(&sha,out);
}
static void selected_format_only(void)
{
    /* Both extents already have valid FAT metadata. Exercise the complete
     * GUI operation with the target on either side of an unrelated volume,
     * both with and without that volume's retained unmounted identity. */
    const uint32_t starts[]={262144,526336};
    for(unsigned target=0;target<2;target++) for(unsigned retained=0;retained<2;retained++) {
        storage_destroy(store);OK(storage_setup(store,0));slot=1;store->raw[1].dev=&media.dev;
        store->vfs.slot_type[3]=VFS_SLOT_OPTICAL;
        uint8_t b[512]={0};b[510]=0x55;b[511]=0xaa;
        for(unsigned i=0;i<2;i++) { b[450+16*i]=0x0c;fs_wr32(b+454+16*i,starts[i]);fs_wr32(b+458+16*i,131072); }
        OK(fake_raw_write(&media,0,b));
        unsigned other=1-target;
        if(retained)retain_fat(5,other+1,starts[other]);
        uint8_t before[32],after[32];hash_extent(starts[other],before);
        struct dm_request request={.op=DM_FORMAT,.region={.disk=1,.number=target+1,.start=starts[target],.sectors=131072},.flags=CIUKI_FORMAT_QUICK,.label="GAMES"};
        OK(pt_read(1,table));request.identity=table->id;int restart=0;char letter=0;
        unsigned events=media.events;
        OK(dm_execute(&request,1,&letter,&restart));CHECK(letter=='E' && !restart);
        CHECK(store->vfs.volumes[4] && store->volumes[4].part.start==starts[target]);
        CHECK(!store->vfs.volumes[5] && store->volumes[5].present==(bool)retained);
        if(retained)CHECK(store->volumes[5].part.start==starts[other] && store->volumes[5].partition==other+1);
        for(unsigned i=events;i<media.events;i++) if(media.trace[i].kind=='W' || media.trace[i].kind=='P')
            CHECK(media.trace[i].lba>=starts[target] && media.trace[i].lba<starts[target]+131072);
        hash_extent(starts[other],after);CHECK(!memcmp(before,after,sizeof(before)));
        /* No wildcard or mismatched extent may mount the other volume. */
        unsigned writes=media.writes;
        CHECK(pt_rescan(1,0,0,&letter)==-EINVAL);
        CHECK(pt_rescan(1,starts[other],131071,&letter)==-ENOENT);
        CHECK(!store->vfs.volumes[5] && media.writes==writes);
    }
    printf("PASS complete dm_execute format/rescan: only selected first/last extent published, unrelated retained/undiscovered FAT volume stays unmounted with exact sector SHA-256 and zero writes\n");
}
static void deleted_ntfs(void)
{
    for(unsigned fail=0;fail<2;fail++) {
        storage_destroy(store);OK(storage_setup(store,0));
        uint8_t b[512]={0};b[510]=0x55;b[511]=0xaa;b[450]=7;fs_wr32(b+454,1700000);fs_wr32(b+458,65536);
        OK(fake_raw_write(&media,0,b));OK(storage_add_disk(store,1,&media.dev));
        struct storage_ntfs *nt=&store->ntfs[0];CHECK(nt->present && nt->ro.mounted && store->vfs.ro_volumes[3]==&nt->ro);
        OK(storage_ntfs_unmount(store,0));CHECK(nt->present && !nt->ro.mounted);
        /* Retain a cached sector after unmount; deletion must forget the device
         * as well as the identity. Reusing that address cannot hit old bytes. */
        OK(cache_read(&store->cache,&nt->io,0,b));
        OK(pt_read(1,table));OK(pt_delete(table,1));
        device_write=media.dev.write;if(fail)media.dev.write=persisted_delete_error;
        int e=pt_commit(table);CHECK(fail ? e<0 : e==0);media.dev.write=device_write;
        CHECK(!nt->present && !nt->part.parent && !nt->ro.state);
        for(unsigned i=0;i<CACHE_DEVICES;i++)CHECK(store->cache.devices[i].dev!=&nt->io);
        unsigned reads=media.reads,writes=media.writes;
        CHECK(storage_ntfs_mount(store,0)==-FS_EINVAL && !store->vfs.ro_volumes[3]);
        CHECK(media.reads==reads && media.writes==writes);
    }
    printf("PASS NTFS unmount/delete/release/remount refusal: real NTFS parser, retained identity and cache forgotten, including persisted write returning EIO\n");
}
static void crafted_kernel_refusals(void)
{
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    OK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    uint8_t b[512],before[512];OK(fake_raw_read(&media,0,before));unsigned writes=media.writes;
    memcpy(b,before,512);fs_wr32(b+470,2049); /* MBR overlaps the live system partition */
    CHECK(storage_disk_io(store,0,&caller,true,0,b,512)==-EINVAL);
    uint64_t capacity=media.dev.capacity;media.dev.capacity=CIUKI_DISK_LBA28+4096;
    memcpy(b,before,512);fs_wr32(b+470,CIUKI_DISK_LBA28-32768);fs_wr32(b+474,65536);
    CHECK(storage_disk_io(store,0,&caller,true,0,b,512)==-EINVAL);
    OK(fake_raw_read(&media,524288,b));fs_wr32(b+470,526337-524288); /* EBR link inside logical data */
    CHECK(storage_disk_io(store,0,&caller,true,524288ull*512,b,512)==-EINVAL);
    OK(fake_raw_read(&media,524288,b));fs_wr32(b+458,CIUKI_DISK_LBA28);
    CHECK(storage_disk_io(store,0,&caller,true,524288ull*512,b,512)==-EINVAL);
    media.dev.capacity=capacity;CHECK(media.writes==writes);
    struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
    OK(storage_disk_control(store,0,&caller,DISK_LEASE_RELEASE,&q,sizeof(q)));preserved();
}
static void disk0_busy(void)
{
    struct storage_volume *v=&store->volumes[4];
    struct partition p={.start=262144,.count=131072,.type=0x0c};
    OK(blkpart_init(&v->part,&media.dev,&p));v->io=v->part.block;v->present=true;v->disk=0;v->drive=4;v->partition=2;
    struct vfs_table *cwd=calloc(1,sizeof(*cwd));CHECK(cwd);
    for(unsigned kind=0;kind<7;kind++) {
        if(kind==0)v->fat.mounted=true;
        if(kind==1)store->vfs.volumes[4]=&v->fat;
        if(kind==2)store->vfs.nodes[VFS_NODES-1]=(struct vfs_node){.refs=1,.volume=&v->fat};
        if(kind==3) { cwd->cwd_cluster[4]=2;store->vfs.tables[VFS_TABLES-1]=cwd; }
        if(kind==4)store->vfs.transaction_users[4]++;
        if(kind==5)v->fat.census=(struct fat_census *)(uintptr_t)1;
        if(kind==6) { uint8_t bytes[512]={0};OK(cache_write(&store->cache,&v->io,0,bytes)); }
        unsigned writes=media.writes;
        OK(pt_read(0,table));CHECK(pt_format(table,p.start,p.count,32,CIUKI_FORMAT_QUICK,"BUSY")<0);
        OK(pt_read(0,table));OK(pt_delete(table,2));CHECK(pt_commit(table)<0 && media.writes==writes);
        if(kind==4)store->vfs.transaction_users[4]--;
        v->fat.census=0;
        if(kind==6)cache_invalidate(&store->cache,&v->io,true);
        v->fat.mounted=false;store->vfs.volumes[4]=0;memset(&store->vfs.nodes[VFS_NODES-1],0,sizeof(struct vfs_node));store->vfs.tables[VFS_TABLES-1]=0;
    }
    free(cwd);memset(v,0,sizeof(*v));
}
static unsigned command_reads,command_writes,command_flushes,fail_command,fail_kind;
static bool power_fault;
static int (*device_flush)(struct blkdev *);
static int fault_read(struct blkdev *d,uint64_t l,uint32_t n,void *b)
{ if(++command_reads==fail_command && fail_kind==0)return -FS_EIO;return device_read(d,l,n,b); }
static int fault_write(struct blkdev *d,uint64_t l,uint32_t n,const void *b)
{
    if(++command_writes==fail_command && fail_kind==1) {
        if(!power_fault)return -FS_EIO;
        media.cut_at=media.events+n; /* last sector of this device command */
    }
    return device_write(d,l,n,b);
}
static int fault_flush(struct blkdev *d)
{
    if(++command_flushes==fail_command && fail_kind==2) {
        if(!power_fault)return -FS_EIO;
        media.cut_at=media.events+media.pending_count+1; /* final durable barrier event */
    }
    return device_flush(d);
}
static bool table_matches(const struct pt_table *actual,const struct pt_table *expected)
{
    return actual->count==expected->count &&
        !memcmp(actual->lba,expected->lba,actual->count*sizeof(actual->lba[0])) &&
        !memcmp(actual->sector,expected->sector,actual->count*512);
}
enum table_edit { ADD_PRIMARY, ADD_EXTENDED, ADD_FIRST, ADD_TAIL, REMOVE_PRIMARY,
    REMOVE_EXTENDED, REMOVE_FIRST, REMOVE_MIDDLE, REMOVE_TAIL, TYPE_PRIMARY, TYPE_LOGICAL, TABLE_EDITS };
static void prepare_edit(enum table_edit edit)
{
    media.reorder=false;fake_reset(&media);primary();
    if(edit!=ADD_PRIMARY && edit!=ADD_EXTENDED && edit!=REMOVE_PRIMARY && edit!=TYPE_PRIMARY) {
        OK(pt_read(0,table));OK(pt_create(table,PT_EXTENDED,524288,1048576));OK(pt_commit(table));
        if(edit!=ADD_FIRST && edit!=REMOVE_EXTENDED) {
            OK(pt_read(0,table));OK(pt_create(table,PT_LOGICAL,526336,131072));OK(pt_commit(table));
            OK(pt_read(0,table));OK(pt_create(table,PT_LOGICAL,660000,131072));OK(pt_commit(table));
            OK(pt_read(0,table));OK(pt_create(table,PT_LOGICAL,800000,131072));OK(pt_commit(table));
        }
    }
    if(edit==TYPE_PRIMARY) {
        uint8_t b[512];OK(fake_raw_read(&media,0,b));b[466]=0x0e;OK(fake_raw_write(&media,0,b));
    }
    OK(pt_read(0,table));
}
static void change_table(enum table_edit edit)
{
    switch(edit) {
    case ADD_PRIMARY: OK(pt_create(table,PT_PRIMARY,400000,65536));break;
    case ADD_EXTENDED: OK(pt_create(table,PT_EXTENDED,524288,1048576));break;
    case ADD_FIRST: OK(pt_create(table,PT_LOGICAL,526336,131072));break;
    case ADD_TAIL: OK(pt_create(table,PT_LOGICAL,940000,131072));break;
    case REMOVE_PRIMARY: OK(pt_delete(table,2));break;
    case REMOVE_EXTENDED: OK(pt_delete(table,3));break;
    case REMOVE_FIRST: OK(pt_delete(table,5));break;
    case REMOVE_MIDDLE: OK(pt_delete(table,6));break;
    case REMOVE_TAIL: OK(pt_delete(table,7));break;
    case TYPE_PRIMARY: table->sector[0][466]=0x0c;break;
    case TYPE_LOGICAL: table->sector[2][450]=0x0c;break;
    default: CHECK(false);
    }
}
static void all_table_boundaries(void)
{
    struct pt_table *old=malloc(sizeof(*old)),*next=malloc(sizeof(*next)),*actual=malloc(sizeof(*actual));
    CHECK(old && next && actual);unsigned cases=0;
    device_read=media.dev.read;device_write=media.dev.write;device_flush=media.dev.flush;
    media.dev.read=fault_read;media.dev.write=fault_write;media.dev.flush=fault_flush;
    for(enum table_edit edit=0;edit<TABLE_EDITS;edit++) for(unsigned mode=0;mode<4;mode++) {
        unsigned events=0,limits[3]={0};
        /* First measure the successful sequence; then cut EVERY sector
         * write and flush persistence boundary, and fail EVERY I/O call. */
        for(unsigned trial=0;trial<1+events+(mode==0 ? limits[0]+limits[1]+limits[2] : 0);trial++) {
            prepare_edit(edit);*old=*table;change_table(edit);*next=*table;
            struct partition_table parts;OK(partition_scan(&media.dev,&parts));
            command_reads=command_writes=command_flushes=0;media.events=0;
            media.reorder=mode!=3;media.cut_mode=mode;
            fail_command=0;
            if(trial && trial<=events)media.cut_at=trial;
            if(trial>events) {
                unsigned at=trial-events;fail_kind=0;
                while(at>limits[fail_kind])at-=limits[fail_kind++];
                fail_command=at;power_fault=false;
            }
            int e=pt_commit(table);fail_command=0;
            if(!trial) {
                OK(e);events=media.events;limits[0]=command_reads;limits[1]=command_writes;limits[2]=command_flushes;
            } else { CHECK(e<0);cases++; }
            fake_power_loss(&media);OK(pt_read(0,actual));
            CHECK(table_matches(actual,old) || table_matches(actual,next));
            preserved();
            for(unsigned i=0;i<media.events;i++)if(media.trace[i].kind=='W' || media.trace[i].kind=='P')
                for(unsigned p=0;p<parts.count;p++)
                    CHECK(media.trace[i].lba<parts.entries[p].start || media.trace[i].lba>=parts.entries[p].start+parts.entries[p].count);
        }
    }
    media.reorder=false;media.dev.read=device_read;media.dev.write=device_write;media.dev.flush=device_flush;
    fake_reset(&media);free(old);free(next);free(actual);
    printf("PASS table atomicity: %u injected cuts/I/O errors across 11 primary/extended/logical create/delete/type edits; exact complete old/new reachable tables, no partition-data writes\n",cases);
}
static void populate(uint32_t start,uint64_t *data_lba,uint8_t hash[32])
{
    struct storage_volume *v=calloc(1,sizeof(*v));CHECK(v);
    struct partition p={.start=start,.count=131072,.type=0x0c};OK(blkpart_init(&v->part,&media.dev,&p));
    struct blkdev *dev=blkpart_device(&v->part);OK(fat_mount(&v->fat,&store->cache,dev,0,p.count,false));
    OK(fat_enable_write(&v->fat));struct fat_entry file;OK(fat_create(&v->fat,v->fat.root,"KEPT.BIN",0,&file));
    uint8_t payload[512];for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(uint8_t)(i*17+start/2048);
    size_t done;OK(fat_write(&v->fat,&file,0,payload,sizeof(payload),&done));CHECK(done==sizeof(payload));
    *data_lba=start+v->fat.data_sector+(file.first-2)*v->fat.spc;
    OK(fat_unmount(&v->fat));fat_census_end(&v->fat);cache_invalidate(&store->cache,dev,true);free(v);
    struct disk_sha256 sha;disk_sha256_init(&sha);disk_sha256_update(&sha,payload,sizeof(payload));disk_sha256_final(&sha,hash);
}
static void all_format_boundaries(void)
{
    /* Just above 512 MiB: exercise the lease-local empty-volume proof,
     * bounded writable activation and publication, as well as type commit. */
    const uint32_t target_sectors=1048584;
    uint8_t expanded[512];OK(fake_raw_read(&media,0,expanded));fs_wr32(expanded+490,1572864);OK(fake_raw_write(&media,0,expanded));
    OK(fake_raw_read(&media,659999,expanded));fs_wr32(expanded+458,target_sectors);OK(fake_raw_write(&media,659999,expanded));
    uint64_t data_lba[2];uint8_t hash[2][32];populate(262144,&data_lba[0],hash[0]);populate(526336,&data_lba[1],hash[1]);
    /* This final matrix never restores the disk baseline: the target may
     * keep any content between failures. Avoid an unused per-sector undo
     * lookup on every write; volatile-cache persistence is unchanged. */
    bool undo=media.undo_enabled;media.undo_enabled=false;
    /* Reformat a third, unrelated logical target, including FAT16 -> FAT32
     * type publication through the real pt_commit, at EVERY I/O call. */
    device_read=media.dev.read;device_write=media.dev.write;device_flush=media.dev.flush;
    media.dev.read=fault_read;media.dev.write=fault_write;media.dev.flush=fault_flush;
    uint8_t original_ebr[512],before[512],after[512];OK(fake_raw_read(&media,659999,original_ebr));
    struct pt_table *old=malloc(sizeof(*old)),*next=malloc(sizeof(*next)),*actual=malloc(sizeof(*actual));CHECK(old && next && actual);
    unsigned limits[3]={0},events=0,cases=0,committed_errors=0;
    /* I/O errors cover reads as well; power loss covers each individual
     * sector, including sectors within an eight-sector formatter command. */
    for(unsigned scenario=0;scenario<5;scenario++) for(unsigned kind=0;kind<(scenario ? 1u : 3u);kind++)
        for(unsigned cut=0;cut<=(scenario ? events : limits[kind]);cut++) {
        power_fault=scenario!=0;media.reorder=scenario && scenario!=4;media.cut_mode=scenario ? scenario-1 : 0;
        memcpy(before,original_ebr,512);before[450]=0x0e;OK(fake_raw_write(&media,659999,before));
        fail_command=0;OK(pt_read(0,table));*old=*table;*next=*table;next->sector[2][450]=0x0c;
        command_reads=command_writes=command_flushes=0;media.events=0;fail_kind=kind;
        fail_command=scenario ? 0 : cut;if(scenario)media.cut_at=cut;
        char letter=0;
        int e=pt_format_attach(table,660000,target_sectors,32,CIUKI_FORMAT_QUICK,"TARGET",&letter);fail_command=0;
        CHECK(!store->raw[0].lease.formatted);
        if(!e)CHECK(letter>='D' && !store->volumes[letter-'A'].fat.readonly && !store->volumes[letter-'A'].fat.mount_pending);
        if(!cut) { CHECK(!e);limits[0]=command_reads;limits[1]=command_writes;limits[2]=command_flushes;events=media.events; }
        else { CHECK(e<0);cases++; }
        fake_power_loss(&media);
        for(unsigned i=0;i<media.events;i++)if(media.trace[i].kind=='W' || media.trace[i].kind=='P')
            CHECK(media.trace[i].lba==659999 || (media.trace[i].lba>=660000 && media.trace[i].lba<660000+target_sectors));
        OK(fake_raw_read(&media,659999,after));
        CHECK(!memcmp(before,after,512) || !memcmp(original_ebr,after,512));
        if(cut && memcmp(before,after,512))committed_errors++;
        OK(pt_read(0,actual));CHECK(table_matches(actual,old) || table_matches(actual,next));
        /* A surviving valid primary boot sector must describe a complete
         * initialized FAT32 volume, never the intermediate metadata. */
        uint8_t boot[512];OK(fake_raw_read(&media,660000,boot));
        if(fs_rd16(boot+510)==0xaa55 && fs_rd16(boot+11)==512) {
            struct storage_volume *v=calloc(1,sizeof(*v));CHECK(v);
            struct partition p={.start=660000,.count=target_sectors,.type=0x0c};OK(blkpart_init(&v->part,&media.dev,&p));
            struct blkdev *dev=blkpart_device(&v->part);OK(fat_mount(&v->fat,&store->cache,dev,0,p.count,false));
            CHECK(v->fat.type==32 && !memcmp(v->fat.volume_label,"TARGET",6));
            OK(fat_scan(&v->fat));
            CHECK(!(v->fat.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT|FAT_RO_LOST)));
            fat_census_end(&v->fat);cache_invalidate(&store->cache,dev,true);free(v);
        }
        /* Simulate losing volatile mount state without clean-unmount writes:
         * the next injected cut starts from the actual persisted disk. */
        for(unsigned d=3;d<26;d++)if(store->volumes[d].present && store->volumes[d].part.start==660000) {
            struct storage_volume *v=&store->volumes[d];v->fat.mounted=false;
            if(store->vfs.volumes[d])OK(vfs_detach(&store->vfs,d));
            fat_census_end(&v->fat);cache_invalidate(&store->cache,&v->io,true);memset(v,0,sizeof(*v));
        }
        for(unsigned i=0;i<2;i++) {
            uint8_t payload[512],actual[32];OK(fake_raw_read(&media,data_lba[i],payload));
            struct disk_sha256 sha;disk_sha256_init(&sha);disk_sha256_update(&sha,payload,sizeof(payload));disk_sha256_final(&sha,actual);
            CHECK(!memcmp(hash[i],actual,32));
        }
    }
    media.reorder=false;media.dev.read=device_read;media.dev.write=device_write;media.dev.flush=device_flush;
    media.undo_enabled=undo;
    free(old);free(next);free(actual);
    printf("PASS format/attach atomicity: %u injected I/O-call failures/per-sector power cuts (four persistence modes); lease proof/activation/attachment cuts, exact old/new tables, complete published FAT32 or invalid boot, populated primary/logical file SHA-256 unchanged; %u errors after table commit (allowed by amendment)\n",cases,committed_errors);
}
static void live_delete_boundaries(void)
{
    unsigned cases=0;
    for (unsigned mode=0;mode<4;mode++) {
        unsigned events=0;
        for (unsigned cut=0;cut<=events;cut++) {
            storage_destroy(store);fake_reset(&media);
            media.reorder=mode!=3;media.cut_mode=mode;
            OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
            primary();OK(pt_read(0,table));OK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES"));
            char letter=0;OK(pt_rescan(0,262144,131072,&letter));CHECK(letter=='D');
            uint8_t old[512],next[512],actual[512];OK(fake_raw_read(&media,0,old));
            memcpy(next,old,512);memset(next+462,0,16);
            OK(pt_read(0,table));OK(pt_delete(table,2));
            unsigned before=media.events;if(cut)media.cut_at=before+cut;
            int e=pt_commit(table);
            if(!cut) { OK(e);events=media.events-before;CHECK(!store->vfs.volumes[3] && !store->volumes[3].present); }
            else { CHECK(e<0);cases++; }
            fake_power_loss(&media);OK(fake_raw_read(&media,0,actual));
            CHECK(!memcmp(actual,old,512) || !memcmp(actual,next,512));preserved();
        }
    }
    storage_destroy(store);fake_reset(&media);media.reorder=false;
    OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    printf("PASS live mounted-data deletion: %u power cuts across clean unmount and table commit, four persistence modes, exact old/new table, no system-data writes\n",cases);
}
static void dirty_volume_mount(void)
{
    storage_destroy(store);fake_reset(&media);media.reorder=false;slot=0;
    OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    OK(pt_read(0,table));OK(pt_create(table,PT_PRIMARY,262144,1048584));OK(pt_commit(table));OK(pt_read(0,table));
    char letter=0;OK(pt_format_attach(table,262144,1048584,32,CIUKI_FORMAT_QUICK,"RECOVER",&letter));CHECK(letter=='D');
    OK(vfs_detach(&store->vfs,3));storage_destroy(store);
    uint8_t boot[512],bytes[512];OK(fake_raw_read(&media,262144,boot));
    uint32_t fat=fs_rd32(boot+36),reserved=fs_rd16(boot+14),root=262144+reserved+2*fat;
    for(unsigned copy=0;copy<2;copy++) {
        uint64_t sec=262144+reserved+(uint64_t)copy*fat;OK(fake_raw_read(&media,sec,bytes));
        fs_wr32(bytes+4,fs_rd32(bytes+4)&~0x08000000u);fs_wr32(bytes+12,0x0fffffffu);OK(fake_raw_write(&media,sec,bytes));
    }
    memset(bytes,0,512);memcpy(bytes,"EMPTY   BIN",11);bytes[11]=FAT_ATTR_ARCHIVE;fs_wr16(bytes+26,3);OK(fake_raw_write(&media,root,bytes));
    OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
}
static void background_open_identity(void)
{
    dirty_volume_mount();uint8_t bytes[512];
    struct storage_volume *v=&store->volumes[3];CHECK(v->fat.mount_pending && v->fat.readonly);
    struct vfs_table handles;OK(vfs_table_init(&store->vfs,&handles,3));
    int empty=vfs_open(&handles,"D:/EMPTY.BIN",VFS_READ,VFS_DENY_NONE,0);CHECK(empty>=0);
    bool old=false;for(unsigned i=0;i<VFS_NODES;i++)if(store->vfs.nodes[i].refs && store->vfs.nodes[i].volume==&v->fat && store->vfs.nodes[i].entry.first==3)old=true;
    CHECK(old);
    /* The worker has no repair authority merely because a volume was found.
     * Setup may start its writer for a different destination; it must never
     * read, repair or flush this unrelated dirty volume. */
    unsigned reads=media.reads,writes=media.writes,flushes=media.flush_calls;
    for(unsigned turn=0;turn<3000;turn++) { v->census_next_ms=0;(void)storage_census_service(store,fs_now_ms()); }
    CHECK(media.reads==reads && media.writes==writes && media.flush_calls==flushes);
    OK(storage_enable_write(store,3));
    /* Transient conditions only: each one ends and the same recovery must
     * still complete afterwards. A failed writer or a replaced medium is a
     * terminal outcome (see background_terminal_outcomes). */
    for(unsigned mode=0;mode<7;mode++) {
        if(mode==1 || mode==5) continue;
        store->setup_mode=mode==0;store->writer_error=0;
        store->vfs.volumes[3]=mode==2 ? 0 : &v->fat;
        store->raw[0].lease.state=mode==3 ? CIUKI_DISK_LEASE_HELD : CIUKI_DISK_LEASE_NONE;
        store->raw[1].dev=mode==4 ? &media.dev : 0;
        store->raw[1].lease.state=mode==4 ? CIUKI_DISK_LEASE_PUBLISHED : CIUKI_DISK_LEASE_NONE;
        media.dev.media_generation=0;v->formatting=mode==6;
        for(unsigned turn=0;turn<3000;turn++) { v->census_next_ms=0;(void)storage_census_service(store,fs_now_ms()); }
        CHECK(media.reads==reads && media.writes==writes && media.flush_calls==flushes && v->fat.mount_pending);
    }
    store->setup_mode=false;store->writer_error=0;store->vfs.volumes[3]=&v->fat;
    store->raw[0].lease.state=CIUKI_DISK_LEASE_NONE;store->raw[1].dev=0;store->raw[1].lease.state=CIUKI_DISK_LEASE_NONE;
    media.dev.media_generation=0;v->formatting=false;
    for(unsigned turn=0;v->fat.census && turn<10000;turn++) {
        unsigned before=media.reads;v->census_next_ms=0;(void)storage_census_service(store,fs_now_ms());CHECK(media.reads-before<=128);
    }
    CHECK(!v->fat.census && !v->fat.readonly && v->fat.dirty_recovered);
    for(unsigned i=0;i<VFS_NODES;i++)if(store->vfs.nodes[i].refs && store->vfs.nodes[i].volume==&v->fat)CHECK(!store->vfs.nodes[i].entry.first);
    int other=vfs_open(&handles,"D:/OTHER.BIN",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);CHECK(other>=0);
    size_t done=0;OK(vfs_write(&handles,other,"other",5,&done));CHECK(done==5);
    int writer=vfs_open(&handles,"D:/EMPTY.BIN",VFS_WRITE,VFS_DENY_NONE,0);CHECK(writer>=0);
    OK(vfs_write(&handles,writer,"fresh",5,&done));CHECK(done==5);OK(vfs_close(&handles,writer));
    uint64_t position=0;OK(vfs_seek(&handles,other,0,0,&position));memset(bytes,0,sizeof(bytes));
    OK(vfs_read(&handles,other,bytes,5,&done));CHECK(done==5 && !memcmp(bytes,"other",5));
    OK(vfs_close(&handles,other));OK(vfs_close(&handles,empty));vfs_table_destroy(&handles);
    storage_destroy(store);fake_reset(&media);OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    puts("PASS background recovery ownership: zero I/O without write authorization, during Setup, writer failure, detach, own/alias lease, replacement media or format; open VFS metadata refreshed before cluster reuse");
}
/* fx-scandiskboot: a pending dirty-volume check whose write authorization can
 * never arrive (writer failure, replaced medium) ends in the terminal FAILED
 * state without a single read, write or flush, and the volume stays read-only
 * instead of holding the mount gate forever. */
static void background_terminal_outcomes(void)
{
    for(unsigned mode=0;mode<2;mode++) {
        dirty_volume_mount();
        struct storage_volume *v=&store->volumes[3];CHECK(v->fat.mount_pending && v->fat.readonly);
        OK(storage_enable_write(store,3));
        CHECK(v->write_requested);
        unsigned reads=media.reads,writes=media.writes,flushes=media.flush_calls;
        if(mode==0) store->writer_error=-FS_EIO; else media.dev.media_generation=1;
        for(unsigned turn=0;turn<3000;turn++) { v->census_next_ms=0;(void)storage_census_service(store,fs_now_ms()); }
        CHECK(media.reads==reads && media.writes==writes && media.flush_calls==flushes);
        CHECK(!v->fat.mount_pending && v->fat.readonly && v->scan_state==CIUKI_SCAN_FAILED);
        store->writer_error=0;media.dev.media_generation=0;
        storage_destroy(store);fake_reset(&media);OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    }
    puts("PASS background recovery terminal outcomes: writer failure and replaced medium fail the pending check with zero I/O");
}
struct deletion_hold { bool entered, release; };
static void *hold_second_drive(void *arg)
{
    struct deletion_hold *h=arg;
    vfs_lock(&store->vfs,vfs_drive_mask(4));
    struct vfs_io_state io=vfs_io_begin_locked(&store->vfs);
    pthread_mutex_lock(&barrier_lock);h->entered=true;pthread_cond_broadcast(&barrier_cond);
    while(!h->release)pthread_cond_wait(&barrier_cond,&barrier_lock);
    pthread_mutex_unlock(&barrier_lock);
    vfs_io_end_locked(&store->vfs,io);vfs_unlock(&store->vfs);return NULL;
}
static void *wait_second_drive(void *arg)
{ (void)arg;vfs_lock(&store->vfs,vfs_drive_mask(4));vfs_unlock(&store->vfs);return NULL; }
static void multi_volume_delete(void)
{
    storage_destroy(store);fake_reset(&media);media.reorder=false;slot=0;
    OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));primary();
    OK(pt_read(0,table));OK(pt_create(table,PT_PRIMARY,526336,131072));OK(pt_commit(table));
    char letter=0;
    for(unsigned i=0;i<2;i++) {
        OK(pt_read(0,table));OK(pt_format_attach(table,i ? 526336 : 262144,131072,32,CIUKI_FORMAT_QUICK,"DATA",&letter));
        CHECK(letter==(char)('D'+i));
    }
    struct ciuki_disk_info lease={.version=CIUKI_DISK_VERSION,.size=sizeof(lease)};
    OK(storage_disk_control(store,0,&caller,DISK_PARTITION_ACQUIRE,&lease,sizeof(lease)));
    struct editor_job job={.deletion=true};OK(fake_raw_read(&media,0,job.mbr));memset(job.mbr+462,0,32);
    /* A dependency on the second target must leave BOTH letters attached. */
    struct vfs_table cwd;OK(vfs_table_init(&store->vfs,&cwd,4));cwd.cwd_cluster[4]=2;
    unsigned writes=media.writes;
    CHECK(storage_disk_io(store,0,&caller,true,0,job.mbr,512)==-EBUSY);
    CHECK(store->vfs.volumes[3] && store->vfs.volumes[4] && media.writes==writes);
    vfs_table_destroy(&cwd);
    struct deletion_hold hold={0};pthread_t holder,editor,waiter;
    CHECK(!pthread_create(&holder,0,hold_second_drive,&hold));
    pthread_mutex_lock(&barrier_lock);
    while(!hold.entered)pthread_cond_wait(&barrier_cond,&barrier_lock);
    pthread_mutex_unlock(&barrier_lock);
    CHECK(!pthread_create(&editor,0,editor_worker,&job));
    uint32_t start=fs_now_ms();
    for (;;) {
        vfs_lock(&store->vfs,0);bool queued=store->vfs.diagnostic_waiters[4]!=0;
        CHECK(store->vfs.volumes[3] && store->vfs.volumes[4] && !(store->vfs.reserved&vfs_drive_mask(3)));
        vfs_unlock(&store->vfs);if(queued)break;CHECK(fs_now_ms()-start<5000);fs_service();
    }
    CHECK(!pthread_create(&waiter,0,wait_second_drive,0));
    for (;;) {
        vfs_lock(&store->vfs,0);bool queued=store->vfs.diagnostic_waiters[4]>=2;vfs_unlock(&store->vfs);
        if(queued)break;CHECK(fs_now_ms()-start<5000);fs_service();
    }
    pthread_mutex_lock(&barrier_lock);hold.release=true;pthread_cond_broadcast(&barrier_cond);pthread_mutex_unlock(&barrier_lock);
    CHECK(!pthread_join(holder,0) && !pthread_join(editor,0) && !pthread_join(waiter,0));
    CHECK(job.result==512 && !store->vfs.volumes[3] && !store->vfs.volumes[4] && store->vfs.volumes[2]);
    struct ciuki_disk_request release={.version=CIUKI_DISK_VERSION,.size=sizeof(release)};
    OK(storage_disk_control(store,0,&caller,DISK_LEASE_RELEASE,&release,sizeof(release)));
    /* The pagefile is an independent dependency, with no open-node masking. */
    OK(pt_read(0,table));OK(pt_create(table,PT_PRIMARY,262144,131072));OK(pt_commit(table));OK(pt_read(0,table));
    OK(pt_format_attach(table,262144,131072,32,CIUKI_FORMAT_QUICK,"PAGE",&letter));CHECK(letter=='D');
    OK(storage_pagefile_bind(store,3,"D:/PAGEFILE.SWP"));CHECK(storage_volume_pagefile(store,&store->volumes[3].fat));
    OK(pt_read(0,table));OK(pt_delete(table,2));writes=media.writes;
    CHECK(pt_commit(table)<0 && media.writes==writes && store->vfs.volumes[3]);
    storage_destroy(store);fake_reset(&media);OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    puts("PASS multi-volume deletion: second-target CWD preflight preserves both letters; active second drive plus queued waiter admits complete set without panic; independent pagefile refusal");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IOLBF,0);
    CHECK(argc==2);OK(fake_open(&media,argv[1]));media.undo_enabled=true;
    store=storage_get();OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));CHECK(store->vfs.volumes[2]);
    OK(fake_raw_read(&media,0,original));table=malloc(sizeof(*table));CHECK(table);disk_set_backend(&backend);
    background_open_identity();background_terminal_outcomes();multi_volume_delete();live_delete_boundaries();all_table_boundaries();cut_primary();safety();cut_logical();logical();crafted_kernel_refusals();disk0_busy();race_exclusion();model_and_failures();
    /* Remount only the newly formatted non-system partition through the
     * same publication path. Reserve D: for an optical drive first. */
    storage_destroy(store);OK(storage_setup(store,0));slot=1;store->raw[1].dev=&media.dev;
    store->vfs.slot_type[3]=VFS_SLOT_OPTICAL;
    /* Temporarily expose only the formatted primary data partition. */
    uint8_t b[512];OK(fake_raw_read(&media,0,b));memset(b+446,0,64);
    b[450]=0x0c;fs_wr32(b+454,1048576);fs_wr32(b+458,131072); /* RAW first */
    b[466]=0x0c;fs_wr32(b+470,262144);fs_wr32(b+474,131072);OK(fake_raw_write(&media,0,b));
    struct storage_volume *raw=&store->volumes[6];
    struct partition rawpart={.start=1048576,.count=131072,.type=0x0c};
    OK(blkpart_init(&raw->part,&media.dev,&rawpart));raw->present=true;raw->disk=1;raw->partition=1;raw->drive=6;raw->error=-FS_EINVAL;
    char letter=0;OK(pt_rescan(1,262144,131072,&letter));CHECK(letter=='E' && store->vfs.volumes[4]);
    CHECK(raw->present && raw->drive==6 && raw->part.start==1048576 && raw->error==-FS_EINVAL);
    struct ciuki_media_format rawformat={.version=CIUKI_MEDIA_VERSION,.size=sizeof(rawformat),.drive=6};
    OK(pt_format_drive(6,false,&rawformat));rawformat.flags=CIUKI_FORMAT_QUICK;strcpy(rawformat.label,"RETRY");
    OK(pt_format_drive(6,true,&rawformat));CHECK(store->vfs.volumes[6]);
    OK(pt_read(1,table));unsigned writes=media.writes;CHECK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"BUSY")<0);CHECK(media.writes==writes);
    store->vfs.transaction_users[4]++;
    OK(pt_delete(table,2));CHECK(pt_commit(table)<0 && media.writes==writes);
    store->vfs.transaction_users[4]--;
    /* Reformat an unmounted FAT16-type extent as FAT32 and publish its
     * type through pt_commit, then retain its pre-existing E: identity. */
    storage_destroy(store);OK(storage_setup(store,0));store->raw[1].dev=&media.dev;
    OK(fake_raw_read(&media,0,b));memcpy(b+446,b+462,16);memset(b+462,0,16);b[450]=0x0e;OK(fake_raw_write(&media,0,b));
    struct partition part={.start=262144,.count=131072,.type=0x0e};
    struct storage_volume *retained=&store->volumes[4];OK(blkpart_init(&retained->part,&media.dev,&part));
    retained->present=true;retained->disk=1;retained->partition=1;retained->drive=4;
    /* A failed publication must preserve the exact letter/extent for FORMAT. */
    struct ciuki_disk_info lease={.version=CIUKI_DISK_VERSION,.size=sizeof(lease)};
    OK(storage_disk_control(store,1,&caller,DISK_PARTITION_ACQUIRE,&lease,sizeof(lease)));
    for(unsigned fail=1;fail<=3;fail++) {
        unsigned pages=fs_host_memory_live(),written=media.writes;
        fs_host_page_fail=fail<3 ? fail : 0;fs_host_contig_fail=fail==3 ? 1 : 0;
        struct ciuki_disk_rescan scan={.version=CIUKI_DISK_VERSION,.size=sizeof(scan),.start=262144,.sectors=131072};
        CHECK(storage_disk_control(store,1,&caller,DISK_PARTITION_RESCAN,&scan,sizeof(scan))==-ENOMEM);
        fs_host_page_fail=fs_host_contig_fail=0;
        CHECK(retained->present && retained->drive==4 && retained->part.start==262144 && retained->part.block.capacity==131072);
        CHECK(media.writes==written && fs_host_memory_live()==pages);
    }
    struct ciuki_disk_request release={.version=CIUKI_DISK_VERSION,.size=sizeof(release)};
    OK(storage_disk_control(store,1,&caller,DISK_LEASE_RELEASE,&release,sizeof(release)));
    media.fail_read=262144;
    CHECK(pt_rescan(1,262144,131072,&letter)<0);media.fail_read=UINT64_MAX;
    CHECK(retained->present && retained->drive==4 && retained->disk==1 && retained->partition==1 &&
          retained->part.parent==&media.dev && retained->part.start==262144 && retained->part.block.capacity==131072);
    struct ciuki_media_format retry={.version=CIUKI_MEDIA_VERSION,.size=sizeof(retry),.drive=4};
    OK(pt_format_drive(4,false,&retry));
    format_publication_exclusion();
    OK(pt_read(1,table));OK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES"));
    OK(pt_read(1,table));CHECK(table->sector[0][450]==0x0c);
    /* Other unmounted data types also support destructive FAT32 format;
     * a mounted/read-only NTFS view remains a protected extent. */
    OK(fake_raw_read(&media,0,b));b[450]=0x07;OK(fake_raw_write(&media,0,b));
    struct storage_ntfs *nt=&store->ntfs[0];OK(blkpart_init(&nt->part,&media.dev,&part));
    nt->present=true;nt->disk=1;nt->drive=5;nt->io.capacity=131072;nt->ro.mounted=true;
    OK(pt_read(1,table));CHECK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES")<0);
    nt->ro.mounted=false;OK(pt_read(1,table));OK(pt_format(table,262144,131072,32,CIUKI_FORMAT_QUICK,"GAMES"));CHECK(!nt->present);
    struct ciuki_media_format f={.version=CIUKI_MEDIA_VERSION,.size=sizeof(f),.drive=4};
    OK(pt_format_drive(4,false,&f));f.flags=CIUKI_FORMAT_QUICK;strcpy(f.label,"GAMES");OK(pt_format_drive(4,true,&f));
    CHECK(store->vfs.volumes[4]);
    selected_format_only();deleted_ntfs();deleted_fat();
    storage_destroy(store);fake_reset(&media);slot=0;OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    primary();logical(); /* Leave formatted fixtures for independent fsck/mtools. */
    all_format_boundaries();
    /* Reboot still discovers both volumes through the ordinary scanner. */
    storage_destroy(store);OK(storage_setup(store,0));OK(storage_add_disk(store,0,&media.dev));
    CHECK(store->vfs.volumes[2] && store->vfs.volumes[3] && store->vfs.volumes[4]);
    CHECK(!strcmp(store->volumes[3].fat.volume_label,"GAMES") && !strcmp(store->volumes[4].fat.volume_label,"LOGICAL"));
    free(table);storage_destroy(store);fake_close(&media);
    printf("PASS diskmgmt: mounted system preservation, primary/logical, FAT32 quick/full, roles, crash boundaries, first-free letter and mounted refusals (%u checks)\n",checks);
    return 0;
}
