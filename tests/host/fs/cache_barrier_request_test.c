/* f3-49b/f1-84 integration: cancellation cannot steal a publication barrier.
 * Production cache/request code; synthetic time and transport only. */
#include "cache.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>

static unsigned checks, writes, flushes;
static uint64_t now;
static bool stopped;
static fs_lock *contended_lock;
static atomic_bool holder_ready, holder_release;
void fs_host_depend(uintptr_t holder,const void *object,unsigned reason) {
    (void)holder; (void)reason;
    if (object==contended_lock) atomic_store(&holder_release,true);
}
static void *hold_cache(void *arg) {
    fs_lock *lock=arg; fs_lock_take(lock); atomic_store(&holder_ready,true);
    while (!atomic_load(&holder_release)) fs_request_pause(NULL);
    fs_lock_drop(lock); return NULL;
}
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"barrier request line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
static uint64_t clock_now(void *arg) { (void)arg; return now; }
/* The cache's own clock (barrier ms evidence) follows the fixture clock. */
uint32_t fs_host_clock_ms(void) { return (uint32_t)(now/1000); }
static bool request_stopped(void *arg) { (void)arg; return stopped; }
static void pause_request(void *arg) { (void)arg; now+=1000; }
static int read_blocks(struct blkdev *d,uint64_t lba,uint32_t count,void *buffer) {
    (void)d; (void)lba; memset(buffer,0,count*512u); return 0;
}
static int write_blocks(struct blkdev *d,uint64_t lba,uint32_t count,const void *buffer) {
    (void)d; (void)lba; (void)count; (void)buffer; writes++; return 0;
}
static int flush_blocks(struct blkdev *d) { (void)d; flushes++; return 0; }

enum wait_case { WRITE_ADMISSION, BARRIER_ADMISSION, GROUP_ADMISSION,
                 BARRIER_LOCK, GROUP_LOCK, COMPLETION_LOCK, OWN_BATCH };
static void cancelled_wait(enum wait_case which,bool cancel) {
    struct block_cache cache;
    struct blkdev dev={.read=read_blocks,.write=write_blocks,.flush=flush_blocks,
        .capacity=8192,.sector_size=512,.media_generation=7,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,65536));
    uint64_t group=0; CHECK(!cache_group_begin(&cache,&dev,&group) && group==1);
    uint8_t bytes[512]={0x49}; CHECK(!cache_write(&cache,&dev,100,bytes));
    struct cache_device *state=&cache.devices[0];
    bool locked=which>=BARRIER_LOCK && which<=COMPLETION_LOCK;
    state->barrier_active=!locked && which!=OWN_BATCH;
    cache.batch_busy=which==OWN_BATCH;
    if (locked) fs_lock_take(&cache.lock);
    struct vfs_wait_info wait={.drives=4};
    struct vfs_request request={.deadline=now+2000000,.now=clock_now,.cancelled=request_stopped,
        .pause=pause_request,.owner=49,.wait=&wait};
    /* Expiration exercises the wait; cancellation exercises pre-admission. */
    stopped=cancel; uint64_t begin=now; int expected=cancel ? -VFS_ECANCELLED : -VFS_ETIMEOUT;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    struct cache_completion completion={0}; uint64_t successor=99;
    unsigned old_writes=writes,old_flushes=flushes; int error;
    if (which==WRITE_ADMISSION) error=cache_write(&cache,&dev,101,bytes);
    else if (which==GROUP_ADMISSION || which==GROUP_LOCK) error=cache_group_begin(&cache,&dev,&successor);
    else if (which==COMPLETION_LOCK) error=cache_completion(&cache,&dev,&completion);
    else error=cache_barrier_record(&cache,&dev,&completion);
    CHECK(error==expected && now==(cancel ? begin : request.deadline));
    CHECK(writes==old_writes && flushes==old_flushes && !state->error);
    CHECK(!state->durability_lost);
    CHECK(state->accepted==1 && !state->durable && state->frontier==1 && cache.dirty_bytes==512);
    CHECK(successor==99 && cache.batch_busy==(which==OWN_BATCH));
    CHECK(state->barrier_active==(!locked && which!=OWN_BATCH));
    if (!cancel) CHECK(wait.valid && wait.reason==VFS_WAIT_CACHE && wait.outcome==-VFS_ETIMEOUT &&
        wait.elapsed_us && wait.elapsed_us<=2000000);
    if (which==BARRIER_ADMISSION || which==BARRIER_LOCK || which==OWN_BATCH)
        CHECK(completion.error==expected && completion.incomplete);
    fs_request_leave(&scope); CHECK(!fs_request_current());
    if (locked) fs_lock_drop(&cache.lock);
    state->barrier_active=false; cache.batch_busy=false;
    CHECK(!cache_barrier_record(&cache,&dev,&completion));
    CHECK(!cache.dirty_bytes && !state->barrier_active && state->frontier==1);
    CHECK(completion.accepted==1 && completion.durable==1 && completion.generation==7);
    CHECK(writes==old_writes+1 && flushes==old_flushes+1);
    CHECK(!completion.incomplete && !state->durability_lost);
    CHECK(!cache_group_begin(&cache,&dev,&successor) && successor==2);
    cache_destroy(&cache);
}
static int flush_error;
static int delayed_flush(struct blkdev *d) {
    (void)d; flushes++;
    if (!flush_error || flush_error==-VFS_ETIMEOUT || fs_error_device(flush_error)) now+=3000000;
    if (flush_error==-VFS_ECANCELLED) stopped=true;
    return flush_error;
}
static void interrupted_flush(int error,bool already_durable) {
    struct block_cache cache;
    struct blkdev dev={.read=read_blocks,.write=write_blocks,.flush=delayed_flush,
        .capacity=8192,.sector_size=512,.media_generation=7,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,65536));
    uint8_t bytes[512]={0x68}; CHECK(!cache_write(&cache,&dev,100,bytes));
    flush_error=0;
    if (already_durable) CHECK(!cache_barrier(&cache,&dev));
    struct fs_flush_evidence flushed={0};
    struct vfs_request request={.deadline=now+2000000,.now=clock_now,.cancelled=request_stopped,.pause=pause_request,.flush_evidence=&flushed};
    stopped=false; flush_error=error;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    struct cache_completion completion;
    int e=cache_barrier_record(&cache,&dev,&completion);
    if (e!=(error ? error : -VFS_ETIMEOUT)) fprintf(stderr,"delayed flush injected=%d result=%d\n",error,e);
    CHECK(e==(error ? error : -VFS_ETIMEOUT));
    CHECK(flushed.bytes==(already_durable ? 0u : 512u));
    CHECK(flushed.ms==((!error || error==-VFS_ETIMEOUT || fs_error_device(error))?3000u:0u));
    struct cache_device *state=&cache.devices[0];
    CHECK(!state->barrier_active);
    CHECK(state->durability_lost==fs_error_device(error));
    CHECK(state->error==(fs_error_device(error) ? error : 0));
    fs_request_leave(&scope);
    if (!fs_error_device(error)) {
        flush_error=0;
        if (error) {
            CHECK(!cache_completion(&cache,&dev,&completion) && completion.incomplete);
            CHECK(!cache_writeback_tick(&cache,fs_now_ms()));
            CHECK(!cache_completion(&cache,&dev,&completion) && !completion.incomplete);
        }
        CHECK(!cache_write(&cache,&dev,101,bytes));
        CHECK(!cache_barrier_record(&cache,&dev,&completion));
        CHECK(completion.accepted==completion.durable && !completion.incomplete);
        CHECK(!state->barrier_pending && !state->durability_lost);
    }
    cache_destroy(&cache);
}
static void cancellation_only(void) {
    struct block_cache cache;
    struct blkdev dev={.read=read_blocks,.write=write_blocks,.flush=flush_blocks,
        .capacity=8192,.sector_size=512,.media_generation=7,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,65536)); CHECK(!cache_attach(&cache,&dev));
    /* A cancellation-only scope has no now/pause callbacks. Retaking the
     * bookkeeping lock must still retire it, even after cancellation. */
    struct vfs_request request={.cancelled=request_stopped};
    for (unsigned cancel=0;cancel<2;cancel++) {
        struct fs_request_scope scope; stopped=cancel; fs_request_enter(&scope,&request);
        CHECK(fs_request_check()==(cancel ? -VFS_ECANCELLED : 0));
        CHECK(blk_request_remaining_ms()==(cancel ? 0u : UINT32_MAX));
        CHECK(cache_error(&cache,&dev)==0);
        contended_lock=&cache.lock; atomic_store(&holder_ready,false); atomic_store(&holder_release,false);
        pthread_t holder; CHECK(!pthread_create(&holder,NULL,hold_cache,contended_lock));
        while (!atomic_load(&holder_ready)) fs_request_pause(NULL);
        CHECK(cache_error(&cache,&dev)==0);
        CHECK(!pthread_join(holder,NULL)); contended_lock=NULL;
        CHECK(atomic_load(&holder_release)); /* both acquisition paths actually waited */
        CHECK(fs_lock_try_take(&cache.lock)); fs_lock_drop(&cache.lock);
        CHECK(fs_lock_take_request(&cache.lock,VFS_WAIT_CACHE)==(cancel ? -VFS_ECANCELLED : 0));
        if (!cancel) fs_lock_drop(&cache.lock);
        else { CHECK(fs_lock_try_take(&cache.lock)); fs_lock_drop(&cache.lock); }
        fs_request_leave(&scope); CHECK(!fs_request_current());
    }
    stopped=false; cache_destroy(&cache);
    puts("PASS cancellation-only scopes: uncontended/contended cache lock acquisition and cancelled retake balance");
}
int main(void) {
    cancellation_only();
    for (unsigned which=WRITE_ADMISSION;which<=OWN_BATCH;which++) {
        cancelled_wait((enum wait_case)which,false);
        cancelled_wait((enum wait_case)which,true);
    }
    for (unsigned clean=0;clean<2;clean++) {
        interrupted_flush(0,clean);
        interrupted_flush(-VFS_ETIMEOUT,clean);
        interrupted_flush(-VFS_ECANCELLED,clean);
        interrupted_flush(-FS_EAGAIN,clean);
        interrupted_flush(-FS_EIO,clean);
    }
    CHECK(!blk_request_pool_host_cleanup());
    printf("PASS cache publication/request integration checks=%u waits=14 dirty/version/frontier/owner/successor preserved\n",checks);
    return 0;
}
