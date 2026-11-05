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
int main(void)
{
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
    /* Includes the worker's deadlines and the 25% device duty cycle, at
     * 111 ms/command + 9 ms/seek. The old per-link pacing takes >4 hours. */
    uint64_t total=paced_ms+4*m.command_ms;
    assert(turns<600 && total<360000);
    printf("PASS storage worker 1 GiB file / 4 KiB clusters: turns=%u scheduled_delay_ms=%llu modeled_total_ms=%llu (<6 minutes, including 25%% device duty), bounded turns and real due checks\n",
        turns,(unsigned long long)paced_ms,(unsigned long long)total);
    storage_destroy(s);assert(!fs_host_memory_live());return 0;
}
