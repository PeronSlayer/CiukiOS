#include "../boot_buffers_fixture.h"
/* Production worker scheduling, with the sparse geometry and command-cost
 * oracle shared with the FAT budget fixture. No image or simulated boot. */
#define main fat_budget_fixture_main
#include "test_mount_budget.c"
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
struct ciuki_boot_info g_boot;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static bool parked,released;
static bool no_bitmap_pages;
void *__real_fs_normal_page_alloc(void);
void *__wrap_fs_normal_page_alloc(void) { return no_bitmap_pages ? 0 : __real_fs_normal_page_alloc(); }
static int paused_read(struct blkdev *d,uint64_t lba,uint32_t count,void *buf)
{
    pthread_mutex_lock(&lock);parked=true;pthread_cond_broadcast(&changed);
    while (!released) pthread_cond_wait(&changed,&lock);
    pthread_mutex_unlock(&lock);return read_blocks(d,lba,count,buf);
}
static void *worker(void *arg) { (void)storage_census_service(arg,fs_now_ms());return 0; }
static struct storage_caller admin={.pid=77,.administrator=true};
static int lease_result;
static void *editor(void *arg)
{
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    lease_result=storage_disk_control(arg,1,&admin,DISK_PARTITION_ACQUIRE,&info,sizeof(info));return 0;
}
static void ownership_transfer(struct storage *s,struct media *m)
{
    m->dev.read=paused_read;pthread_t a,b;assert(!pthread_create(&a,0,worker,s));
    pthread_mutex_lock(&lock);while(!parked)pthread_cond_wait(&changed,&lock);pthread_mutex_unlock(&lock);
    assert(!pthread_create(&b,0,editor,s));
    for (;;) {
        vfs_lock(&s->vfs,0);bool waiting=s->vfs.diagnostic_waiters[3]!=0;
        assert(s->raw[1].lease.state==CIUKI_DISK_LEASE_NONE);vfs_unlock(&s->vfs);
        if (waiting) break;fs_service();
    }
    pthread_mutex_lock(&lock);released=true;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&lock);
    assert(!pthread_join(a,0) && !pthread_join(b,0) && !lease_result);m->dev.read=read_blocks;
    unsigned reads=m->read_sectors,writes=m->writes,flushes=m->flushes;
    for (unsigned i=0;i<10;i++) (void)storage_census_service(s,s->volumes[3].census_next_ms);
    assert(m->read_sectors==reads && m->writes==writes && m->flushes==flushes);
    struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
    assert(!storage_disk_control(s,1,&admin,DISK_LEASE_RELEASE,&q,sizeof(q)));
    puts("PASS recovery/editor race: lease waits for in-flight unlocked census I/O, then every background turn performs zero I/O until release");
}
static void directory_schedule(bool lfn)
{
    struct media m;init(&m,4,64);m.dirty=m.large_directory=true;
    m.directory_clusters=64;m.directory_lfn=lfn; /* exactly 65,536 slots */
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,1,&m.dev));
    struct storage_volume *v=&s->volumes[3];v->fat.strict_names=true;
    uint64_t published_cost=m.command_ms;
    assert(!storage_enable_write(s,3));
    unsigned turns=0;uint64_t paced_ms=0;uint32_t began=fs_now_ms();
    while (v->fat.census && turns<1000) {
        uint32_t due=v->census_next_ms ? v->census_next_ms : fs_now_ms();
        unsigned reads=m.read_sectors;uint64_t cost=m.command_ms;
        if (v->census_next_ms) {
            (void)storage_census_service(s,due-1);assert(reads==m.read_sectors);
        }
        (void)storage_census_service(s,due);turns++;
        assert(m.read_sectors-reads<=128 && m.command_ms-cost<=8u*120u);
        uint32_t end=fs_now_ms();
        if ((int32_t)(v->census_next_ms-end)>0) paced_ms+=v->census_next_ms-end;
    }
    if (v->fat.census || v->fat.readonly || !v->fat.dirty_recovered)
        fprintf(stderr,"directory schedule: lfn=%u turns=%u census=%u pending=%u readonly=%u reasons=%x complete=%u recovered=%u state=%u result=%d error=%d\n",
                lfn,turns,v->fat.census!=0,v->fat.mount_pending,v->fat.readonly,v->fat.ro_reasons,
                v->fat.scan_complete,v->fat.dirty_recovered,v->scan_state,v->scan_result,v->error);
    if (v->fat.census) fprintf(stderr,"percent=%u layout=%u defrag=%u reads=%u passes=%u extent=%u bitmap=%u available=%u\n",
        v->scan_percent,v->fat.layout_probe_pending,v->fat.defrag_find,m.reads,v->fat.scan_passes,
        v->fat.scan_extent,v->fat.scan_needed_bytes,v->fat.scan_available_bytes);
    assert(!v->fat.census && !v->fat.readonly && v->fat.dirty_recovered);
    assert(!v->fat.lfn_invalid && !v->fat.lfn_orphans && !v->fat.lfn_bad_checksum);
    /* Measure the read-only interval from publication through activation.
     * Discovery before publication has its independent bounded-mount proof. */
    uint64_t total=paced_ms+(m.command_ms-published_cost);
    printf("directory schedule lfn=%u turns=%u delay=%llu modeled_readonly_ms=%llu host=%u\n",lfn,turns,
        (unsigned long long)paced_ms,(unsigned long long)total,fs_now_ms()-began);
    assert(turns<400 && paced_ms<10000 && total<90000 && fs_now_ms()-began<5000);
    storage_destroy(s);assert(!fs_host_memory_live());
    puts("PASS production directory schedule: 65,536 slots, full validation/repair/reconstruction, bounded turns, real deadlines, no per-slot pacing");
}
static void shared_workspace(void)
{
    struct media a,b;init(&a,4,64);init(&b,4,64);a.dirty=b.dirty=true;
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,1,&a.dev) && !storage_add_disk(s,2,&b.dev));
    assert(!storage_enable_write(s,3) && !storage_enable_write(s,4));
    no_bitmap_pages=true;
    bool waited=false;unsigned turns=0;
    while ((s->volumes[3].fat.census || s->volumes[4].fat.census) && turns++<1000) {
        uint32_t due=fs_now_ms();
        for(unsigned d=3;d<=4;d++) if(s->volumes[d].fat.census) {
            uint32_t next=s->volumes[d].census_next_ms;
            /* Admit BOTH due volumes on this service call. Picking only
             * the earliest synthetic deadline can keep serving one letter
             * until completion before the other ever requests a bitmap. */
            if((int32_t)(next-due)>0)due=next;
        }
        /* Both have attempted fallback while exactly one owns the shared
         * workspace. Observe before service: the owner may finish in it. */
        if(s->cache.workspace_in_use && s->volumes[3].fat.census && s->volumes[4].fat.census &&
            s->volumes[3].fat.scan_available_bytes && s->volumes[4].fat.scan_available_bytes) waited=true;
        (void)storage_census_service(s,due);
    }
    no_bitmap_pages=false;
    if(!waited || turns>=1000 || s->cache.workspace_in_use)
        fprintf(stderr,"workspace retry: waited=%u turns=%u busy=%u D:census=%u pending=%u complete=%u E:census=%u pending=%u complete=%u\n",
            waited,turns,s->cache.workspace_in_use,s->volumes[3].fat.census!=0,s->volumes[3].fat.mount_pending,s->volumes[3].fat.scan_complete,
            s->volumes[4].fat.census!=0,s->volumes[4].fat.mount_pending,s->volumes[4].fat.scan_complete);
    assert(waited && turns<1000 && !s->cache.workspace_in_use);
    for(unsigned d=3;d<=4;d++) {
        struct fat_volume *v=&s->volumes[d].fat;
        assert(!v->census && v->scan_complete && v->dirty_recovered && !v->readonly);
    }
    storage_destroy(s);assert(!fs_host_memory_live());
    puts("PASS simultaneous fallback scans: second census retries EBUSY, acquires released workspace and becomes writable, no lost census or leaked pages");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct media m;init(&m,4,8);m.dirty=true;m.chain_length=262144;
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,1,&m.dev));
    struct storage_volume *v=&s->volumes[3];
    assert(v->fat.mount_pending && v->fat.readonly);
    assert(!storage_enable_write(s,3));
    ownership_transfer(s,&m);
    unsigned turns=0;uint64_t paced_ms=0;
    while (v->fat.census && turns<2000) {
        uint32_t due=v->census_next_ms ? v->census_next_ms : fs_now_ms();
        unsigned reads=m.read_sectors;uint64_t cost=m.command_ms;
        /* Also exercise the not-yet-due branch. Never reset the deadline. */
        if (v->census_next_ms) {
            (void)storage_census_service(s,due-1);assert(reads==m.read_sectors);
        }
        (void)storage_census_service(s,due);turns++;
        assert(m.read_sectors-reads<=128 && m.command_ms-cost<=8u*120u);
        uint32_t end=fs_now_ms();
        if ((int32_t)(v->census_next_ms-end)>0) paced_ms+=v->census_next_ms-end;
    }
    assert(!v->fat.census && !v->fat.readonly && v->fat.dirty_recovered);
    /* Includes the worker's deadlines at 111 ms/command + 9 ms/seek.
     * Pending integrity is foreground work with a one-tick yield; the 25%
     * duty cycle now applies only to ordinary free-space maintenance. */
    uint64_t total=paced_ms+m.command_ms;
    assert(turns<600 && total<360000);
    printf("PASS storage worker 1 GiB file / 4 KiB clusters: turns=%u scheduled_delay_ms=%llu modeled_total_ms=%llu (<6 minutes), bounded turns and real due checks\n",
        turns,(unsigned long long)paced_ms,(unsigned long long)total);
    storage_destroy(s);assert(!fs_host_memory_live());
    directory_schedule(false);directory_schedule(true);shared_workspace();return 0;
}
