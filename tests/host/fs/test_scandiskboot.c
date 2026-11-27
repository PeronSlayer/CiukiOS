#include "../boot_buffers_fixture.h"
/* Sparse 58.6 GiB FAT32 data volume; production storage worker, no image. */
#define main budget_fixture_main
#include "test_mount_budget.c"
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
struct ciuki_boot_info g_boot;
static bool pressure;
void *__real_fs_normal_page_alloc(void);
void *__wrap_fs_normal_page_alloc(void) { return pressure ? NULL : __real_fs_normal_page_alloc(); }

static struct ciuki_scan_progress progress(struct storage *s,unsigned d,unsigned action)
{
    struct ciuki_scan_progress r={.action=action};
    assert(!storage_scan_progress(s,d,&r));
    assert(r.version==CIUKI_SCAN_PROGRESS_VERSION && r.size==sizeof(r) && r.drive==d);
    return r;
}
static uint64_t finish(struct storage *s,struct media *m,struct storage_volume *v,bool success)
{
    unsigned turns=0,percent=0;uint64_t delay=0;
    while (v->fat.census && turns++<10000) {
        uint32_t due=v->census_next_ms ? v->census_next_ms : fs_now_ms();
        unsigned reads=m->read_sectors,writes=m->writes;bool proved=v->fat.scan_complete;
        (void)storage_census_service(s,due);
        assert(m->read_sectors-reads<=128);
        if (!proved && !v->fat.scan_complete) assert(m->writes==writes);
        struct ciuki_scan_progress r=progress(s,v->drive,CIUKI_SCAN_QUERY);
        assert(r.percent>=percent && r.percent<=100);percent=r.percent;
        assert((r.percent==100)==(r.state==CIUKI_SCAN_READY || (r.state==CIUKI_SCAN_SKIPPED && !v->fat.readonly)));
        uint32_t now=fs_now_ms();
        if ((int32_t)(v->census_next_ms-now)>0) delay+=v->census_next_ms-now;
    }
    struct ciuki_scan_progress r=progress(s,v->drive,CIUKI_SCAN_QUERY);
    assert(turns<10000 && !v->fat.mount_pending);
    if (success) assert((r.state==CIUKI_SCAN_READY || (r.state==CIUKI_SCAN_SKIPPED && v->fat.dirty_preserved)) &&
                        !v->fat.readonly && r.percent==100);
    else assert(r.state==CIUKI_SCAN_FAILED && v->fat.readonly && r.result<0);
    printf("large dirty data volume: spc=%u clusters=%u turns=%u commands=%u sectors_read=%u command_ms=%llu delay_ms=%llu modeled_ms=%llu state=%u\n",
           m->spc,m->clusters,turns,m->reads,m->read_sectors,(unsigned long long)m->command_ms,
           (unsigned long long)delay,(unsigned long long)(m->command_ms+delay),r.state);
    return m->command_ms+delay;
}

static void large_case(unsigned kind)
{
    struct media m;init(&m,59,kind==1 ? 8 : 64);m.dirty=true;
    m.dev.media_generation=7;
    m.chain_length=kind==1 ? 262144 : 0;
    m.orphan=kind==2 || kind==5;m.cross=kind==3;
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,1,&m.dev));
    struct storage_volume *v=&s->volumes[3];
    assert(v->fat.mount_pending && v->fat.readonly && !m.writes);
    unsigned unrequested_reads=m.reads;
    (void)storage_census_service(s,fs_now_ms());
    assert(!v->error && v->fat.census && m.reads==unrequested_reads);
    if (kind==4) storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
    assert(!storage_enable_write(s,3));
    if (kind==4) assert(progress(s,3,CIUKI_SCAN_QUERY).state==CIUKI_SCAN_SKIPPED);
    else for (unsigned i=0;i<10;i++) (void)storage_census_service(s,v->census_next_ms);
    if (kind==4) {
        /* fx-diskresize: Skip at boot omits the repair, not the read-only
         * proof; the worker keeps proving (no writes) and then admits the
         * consistent volume with its dirty indication kept. */
        unsigned writes=m.writes;
        for (unsigned i=0;i<20;i++) (void)storage_census_service(s,v->census_next_ms);
        assert(m.writes==writes && m.reads>unrequested_reads && v->fat.readonly);
        assert(progress(s,3,CIUKI_SCAN_QUERY).state==CIUKI_SCAN_SKIPPED);
    }
    if (kind==2 || kind==5) {
        if (kind==5) {
            while (!v->fat.scan_complete) (void)storage_census_service(s,v->census_next_ms);
        }
        /* A started repair (proof complete, kind 5) finishes; before it,
         * Skip turns the rest of the check into the proof only. */
        unsigned skip_state=progress(s,3,CIUKI_SCAN_SKIP).state;
        assert(skip_state==(kind==5 ? CIUKI_SCAN_CHECKING : CIUKI_SCAN_SKIPPED));
        unsigned reads=m.reads,writes=m.writes,flushes=m.flushes;
        assert(!storage_enable_write(s,3)); /* a repeated activation cannot undo Skip */
        assert(progress(s,3,CIUKI_SCAN_QUERY).state==skip_state);
        assert(m.reads==reads && m.writes==writes && m.flushes==flushes && v->fat.readonly);
        assert(progress(s,3,CIUKI_SCAN_START).state==CIUKI_SCAN_CHECKING);
        assert(!storage_enable_write(s,3)); /* nor can autoscan=0 undo Start */
        assert(m.reads==reads && m.writes==writes); /* controls perform no I/O */
    }
    if (kind==5) pressure=true;
    uint64_t cost=finish(s,&m,v,kind!=3);
    pressure=false;
    if (!kind) {
        /* Previous production pacing projects 244875 ms on this same
         * 59 GiB geometry/cost oracle. No data-area surface scan. */
        assert(cost<70000 && m.read_sectors<2*m.fat+512 && v->fat.scan_passes==1);
        assert(v->fat.free_clusters==v->fat.clusters-2);
    }
    if (kind==3) assert(!m.writes);
    if (m.orphan) {
        uint32_t value;assert(!fat_get_cluster(&v->fat,m.far,&value) && !value);
        assert(v->fat.repaired_lost==1);
    }
    if (kind==4) assert(v->fat.dirty_preserved && !v->fat.dirty_recovered && !v->fat.repaired_lost);
    storage_destroy(s);assert(!fs_host_memory_live());
}

static void interrupted_device(bool replaced)
{
    struct media m;init(&m,59,64);m.dirty=true;
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,1,&m.dev) && !storage_enable_write(s,3));
    if (replaced) m.dev.media_generation++;
    else m.fail_read=true;
    finish(s,&m,&s->volumes[3],false);
    assert(!m.writes);storage_destroy(s);assert(!fs_host_memory_live());
}

static int partition_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    struct media *m=d->ctx;
    if (lba>=2048) return read_blocks(&m->dev,lba-2048,count,out);
    assert(count==1);memset(out,0,512);
    if (!lba) {
        uint8_t *b=out;b[446]=0x80;b[450]=0x0c;fs_wr32(b+454,2048);
        fs_wr32(b+458,m->total);fs_wr16(b+510,0xaa55);
    }
    return 0;
}
static int partition_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *in)
{ assert(lba>=2048);struct media *m=d->ctx;return write_blocks(&m->dev,lba-2048,count,in); }
static int partition_flush(struct blkdev *d) { struct media *m=d->ctx;return flush_blocks(&m->dev); }

static void two_volumes(void)
{
    struct media c,d;init(&c,4,64);init(&d,59,64);c.dirty=d.dirty=true;
    struct blkdev disk=c.dev;disk.capacity+=2048;disk.read=partition_read;
    disk.write=partition_write;disk.flush=partition_flush;
    struct storage *s=storage_get();assert(!storage_setup(s,128*1024));
    assert(!storage_add_disk(s,0,&disk) && !storage_add_disk(s,1,&d.dev));
    assert(s->volumes[2].present && s->volumes[3].present);
    assert(!storage_enable_write(s,2) && !storage_enable_write(s,3));
    unsigned before=d.reads;
    pressure=true;storage_system_volume_settle(s,&s->volumes[2]);pressure=false;
    assert(!s->volumes[2].fat.readonly && d.reads>before);
    finish(s,&d,&s->volumes[3],true);
    storage_destroy(s);assert(!fs_host_memory_live());
    puts("PASS both fixed volumes progress during C: settle under bitmap pressure; D: finishes without a reboot");
}

int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    for (unsigned kind=0;kind<6;kind++) large_case(kind);
    interrupted_device(false);interrupted_device(true);two_volumes();
    puts("PASS ScanDisk boot: bounded large-volume check, proof before writes, progress, skip (proof-only admission)/resume, orphan repair, cross-link and I/O refusal, generation revocation, C:/D: ordering");
    return 0;
}
