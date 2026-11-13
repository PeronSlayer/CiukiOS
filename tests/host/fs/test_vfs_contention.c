/* Real FAT/cache/VFS, a stalled device write, and two diagnostic task owners.
 * No guest images or kernel scheduling model. SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdatomic.h>

static struct vfs v;
static struct fat_volume volume;
static struct block_cache cache;
static uint8_t *disk;
static atomic_bool stall, in_device, release_device;
static atomic_bool stall_read, in_read, release_read;
static unsigned hold_records, wait_records;
static uint32_t held_ms, waited_ms;
static unsigned threshold_holds;
static atomic_bool fake_clock;
static atomic_uint clock_ms;
static unsigned timeout_kind, timeout_records;
static _Thread_local unsigned namespace_locks, volume_locks;
void __real_fs_lock_acquired(fs_lock *);
void __real_fs_lock_released(fs_lock *);
void __wrap_fs_lock_acquired(fs_lock *l) {
    __real_fs_lock_acquired(l);
    namespace_locks+=l==&v.lock;
    for (unsigned d=0;d<26;d++) volume_locks+=l==&v.volume_lock[d];
}
void __wrap_fs_lock_released(fs_lock *l) {
    namespace_locks-=l==&v.lock;
    for (unsigned d=0;d<26;d++) volume_locks-=l==&v.volume_lock[d];
    __real_fs_lock_released(l);
}
uint32_t fs_host_clock_ms(void) {
    if (fake_clock) return clock_ms;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint32_t)((uint64_t)t.tv_sec*1000+(uint32_t)t.tv_nsec/1000000);
}
static void pause_ms(unsigned ms) { struct timespec t={ms/1000,(long)(ms%1000)*1000000}; nanosleep(&t,0); }
static int read_disk(struct blkdev *d,uint64_t lba,uint32_t n,void *b) {
    if (atomic_exchange(&stall_read,false)) {
        atomic_store(&in_read,true);
        while (!atomic_load(&release_read)) pause_ms(1);
    }
    assert(!blkdev_range(d,lba,n)); memcpy(b,disk+lba*512,n*512); return 0;
}
static int write_disk(struct blkdev *d,uint64_t lba,uint32_t n,const void *b) {
    assert(!blkdev_range(d,lba,n));
    if (atomic_exchange(&stall,false)) {
        /* The mutation guard, not namespace, spans the slow device call. */
        atomic_store(&in_device,true);
        uint32_t deadline=fs_now_ms()+10000;
        while (!atomic_load(&release_device)) { assert((int32_t)(fs_now_ms()-deadline)<0); pause_ms(1); }
    }
    memcpy(disk+lba*512,b,n*512); return 0;
}
static int flush_disk(struct blkdev *d) { (void)d; return 0; }
static uint64_t now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000; }
static void pause_request(void *arg) { (void)arg; pause_ms(1); }
static struct vfs_request writer_request={.now=now,.pause=pause_request,
    .task={.name="log writer",.id=17}};
static struct vfs_request waiter_request={.now=now,.pause=pause_request,
    .task={.name="files",.id=29}};
static struct vfs_table writer, waiter, peer;
static int handle, peer_handle;
static void *watched_read_thread(void *arg) {
    (void)arg; uint8_t bytes[512]; size_t done=0;
    struct vfs_request request={.now=now,.pause=pause_request,.deadline=now(0)+10000000,
        .task={.name="ciuki-shell",.id=136},.operation="read",.site="ssh-log"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    assert(!vfs_read(&peer,peer_handle,bytes,sizeof(bytes),&done) && done==sizeof(bytes));
    fs_request_leave(&scope); return 0;
}
static void *native_read_thread(void *arg) {
    uint8_t bytes[512]; size_t done=0; uint64_t pos=0;
    struct vfs_request request={.now=now,.pause=pause_request,.deadline=now(0)+1000000,
        .operation="read",.site="native",.urgent_reader=arg!=0};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    struct vfs_description *d=peer.handles[peer_handle];
    vfs_lock(&v,0);
    assert(!vfs_read_identity_locked(&v,d->node->identity,d->node->volume,&d->node->entry,
        &d->cursor,&d->stream,&d->io_active,&pos,&d->position,false,0,0,bytes,sizeof(bytes),&done));
    assert(!v.active && !d->io_active && v.readers[2]==(arg ? 1u : 0u) && done==sizeof(bytes));
    vfs_unlock(&v);
    fs_request_leave(&scope);
    for (unsigned i=0;i<sizeof(bytes);i++) assert(bytes[i]==0x5a);
    return 0;
}
void vfs_hold_observer(char drive,uint32_t ms,const struct vfs_hold_info *h,uint32_t waiters) {
    assert(!namespace_locks && !volume_locks);
    if (drive=='D') {
        assert(fake_clock && !waiters && h->task.id==43 && !strcmp(h->task.name,"abcdefghijklmno"));
        assert(!strcmp(h->op,"log_reserve") && ms==(threshold_holds ? 75u : 50u));
        assert(h->read_bytes==28 && h->chain_steps==3);
        threshold_holds++; return;
    }
    if (strcmp(h->op,"write")) return;
    assert(drive=='C' && ms>=150 && !strcmp(h->task.name,"log_writer") && h->task.id==17);
    assert(waiters==1); held_ms=ms; hold_records++;
}
void vfs_wait_observer(char drive,uint32_t ms,char holder,const char *reason,
                       const struct fs_task_identity *task,const struct vfs_hold_info *h) {
    assert(!namespace_locks && !volume_locks);
    if (timeout_kind) {
        assert(drive=='C' && ms==250 && task->id==29 && h->task.id==43);
        assert(!strcmp(task->name,"files") && !strcmp(h->op,"log_reserve"));
        assert(holder==(timeout_kind==1 ? '-' : 'C'));
        assert(!strcmp(reason,timeout_kind==1 ? "namespace:timeout" : "volume:timeout"));
        timeout_records++; return;
    }
    assert(drive=='C' && holder=='C' && ms>=100 && !strcmp(reason,"volume"));
    assert(!strcmp(task->name,"files") && task->id==29);
    assert(!strcmp(h->task.name,"log_writer") && h->task.id==17 && !strcmp(h->op,"write"));
    waited_ms=ms; wait_records++;
}
static void *write_thread(void *arg) {
    (void)arg; uint8_t data[512]; memset(data,0x86,sizeof(data)); size_t done=0;
    /* Keep the old whole-operation path as the diagnostic negative control.
     * f1-89's T23 replay separately requires the public transactional write
     * to have no long hold. Do not lower these observer thresholds. */
    assert(!vfs_admit(&v,1u<<2,writer.request)); vfs_tag_locked(&v,"write");
    struct vfs_node *node=writer.handles[handle]->node; v.io_file[2]=node;
    assert(!VFS_IO(&v,fat_write(&volume,&node->entry,0,data,sizeof(data),&done)) && done==sizeof(data));
    /* This negative control deliberately retains its whole-operation guard
     * across an explicit sync; ordinary writes now acknowledge cache bytes. */
    assert(!VFS_IO(&v,fat_commit(&volume)));
    v.io_file[2]=0; vfs_unlock(&v); return 0;
}
static void *wait_thread(void *arg) {
    (void)arg; struct fat_entry e; assert(!vfs_stat(&waiter,"C:/TEST.BIN",&e) && e.size==512); return 0;
}
/* A metadata mutation (the attribute byte): unlike a stat (f1-93), its
 * ticket still waits for in-flight open-file readers. */
static void *attrib_thread(void *arg) {
    (void)arg; assert(!vfs_attrib(&waiter,"C:/TEST.BIN",FAT_ATTR_ARCHIVE)); return 0;
}
static void timeout_pause(void *arg) { (void)arg; clock_ms+=125; }
static void *timeout_thread(void *arg) {
    (void)arg; struct vfs_request r=waiter_request;
    r.pause=timeout_pause; r.deadline=now(0)+150000;
    assert(vfs_admit(&v,1u<<2,&r)==-VFS_ETIMEOUT);
    assert(!namespace_locks && !volume_locks); return 0;
}
int main(void) {
    disk=calloc(2880,512); assert(disk);
    disk[0]=0xeb; disk[1]=0x3c; disk[2]=0x90;
    fs_wr16(disk+11,512); disk[13]=1; fs_wr16(disk+14,1); disk[16]=2;
    fs_wr16(disk+17,224); fs_wr16(disk+19,2880); disk[21]=0xf0;
    fs_wr16(disk+22,9); fs_wr16(disk+510,0xaa55);
    for (unsigned i=0;i<2;i++) { uint8_t *f=disk+(1+i*9)*512; f[0]=0xf0; f[1]=f[2]=0xff; }
    struct blkdev dev={.read=read_disk,.write=write_disk,.flush=flush_disk,
        .sector_size=512,.capacity=2880,.write_cache_state=BLKDEV_CACHE_DISABLED};
    assert(!cache_init(&cache,0) && !fat_mount(&volume,&cache,&dev,0,2880,true));
    vfs_init(&v); assert(!vfs_attach(&v,2,&volume));
    assert(!vfs_table_init(&v,&writer,2) && !vfs_table_init(&v,&waiter,2) && !vfs_table_init(&v,&peer,2));
    handle=vfs_open(&writer,"C:/TEST.BIN",VFS_READ|VFS_WRITE|VFS_CREATE,0,0); assert(handle>=0);
    peer_handle=vfs_open(&peer,"C:/PEER.BIN",VFS_READ|VFS_WRITE|VFS_CREATE,0,0); assert(peer_handle>=0);
    uint8_t seed[512];memset(seed,0x5a,sizeof(seed));size_t seeded;
    assert(!vfs_write(&peer,peer_handle,seed,sizeof(seed),&seeded) && seeded==sizeof(seed));
    uint64_t at;assert(!vfs_seek(&peer,peer_handle,0,VFS_SEEK_SET,&at));
    writer_request.deadline=waiter_request.deadline=now(0)+10000000;
    writer.request=&writer_request; waiter.request=&waiter_request;
    atomic_store(&stall,true); pthread_t a,b; assert(!pthread_create(&a,0,write_thread,0));
    uint32_t deadline=fs_now_ms()+10000;
    while (!atomic_load(&in_device)) { assert((int32_t)(fs_now_ms()-deadline)<0); pause_ms(1); }
    assert(fs_lock_try_take(&v.lock)); assert(v.mutating==(1u<<2) && !v.active);
    fs_lock_drop(&v.lock);
    pthread_t c; assert(!pthread_create(&c,0,native_read_thread,0) && !pthread_join(c,0));
    assert(!atomic_load(&release_device)); /* completed before the writer's device wait ends */
    assert(!pthread_create(&b,0,wait_thread,0));
    for (;;) {
        fs_lock_take(&v.lock); bool queued=v.diagnostic_waiters[2]==1; fs_lock_drop(&v.lock);
        if (queued) break;
        assert((int32_t)(fs_now_ms()-deadline)<0); pause_ms(1);
    }
    pause_ms(150); atomic_store(&release_device,true);
    assert(!pthread_join(a,0) && !pthread_join(b,0));
    assert(hold_records==1 && wait_records==1 && held_ms>=waited_ms);
    /* f1-93: a stat changes no chain, so it is admitted beside an
     * outstanding desktop reader instead of waiting for its device read. */
    vfs_lock(&v,0); v.readers[2]++; vfs_unlock(&v);
    assert(!pthread_create(&b,0,wait_thread,0) && !pthread_join(b,0));
    vfs_lock(&v,0); assert(v.readers[2]==1 && !v.diagnostic_waiters[2]); vfs_unlock(&v);
    /* A normal metadata ticket is queued behind an outstanding desktop
     * reader. The deadline reader passes that ticket before it is released. */
    assert(!pthread_create(&b,0,attrib_thread,0));
    for (;;) {
        vfs_lock(&v,0); bool queued=v.diagnostic_waiters[2]==1; vfs_unlock(&v);
        if (queued) break; pause_ms(1);
    }
    assert(!pthread_create(&c,0,native_read_thread,(void *)1) && !pthread_join(c,0));
    vfs_lock(&v,0); assert(v.readers[2]==1); v.readers[2]--;
    fs_event_wake(&v.volume_changed); vfs_unlock(&v);
    assert(!pthread_join(b,0));
    puts("PASS f1-87 native identity reader completes during unrelated write; deadline reader passes queued normal metadata behind desktop reader; f1-93 stat beside the reader");
    /* fx-q1freeze: a real private FAT read can be named BEFORE it returns,
     * without waiting for a drive reservation or namespace. This read has
     * no writer heartbeat to stall and no release-time record yet. */
    assert(!fat_commit(&volume)); cache_invalidate(&cache,&dev,false);
    assert(!vfs_seek(&peer,peer_handle,0,VFS_SEEK_SET,&at));
    fake_clock=true; clock_ms=100000; atomic_store(&stall_read,true);
    assert(!pthread_create(&c,0,watched_read_thread,0));
    for (unsigned tries=0;!atomic_load(&in_read);tries++) { assert(tries<5000); pause_ms(1); }
    struct vfs_read_watch rows[VFS_READ_WATCH_RECORDS];
    assert(!vfs_read_watch_snapshot(&v,99999,rows)); /* caller sampled before reader began */
    assert(!vfs_read_watch_snapshot(&v,101999,rows));
    assert(vfs_read_watch_snapshot(&v,102000,rows)==1);
    assert(rows[0].drive==2 && rows[0].ms==2000 && rows[0].token);
    assert(rows[0].owner.task.id==136 && !strcmp(rows[0].owner.task.name,"ciuki-shell"));
    assert(rows[0].owner.file_read && rows[0].owner.read_bytes==512 && !strcmp(rows[0].owner.site,"ssh-log"));
    assert(!namespace_locks && !volume_locks && !v.reserved && !v.active);
    fs_lock_take(&v.lock);
    assert(vfs_read_watch_snapshot(&v,102000,rows)==-FS_EBUSY); /* same-thread namespace cannot block */
    fs_lock_drop(&v.lock);
    clock_ms=102000; atomic_store(&release_read,true);
    assert(!pthread_join(c,0));
    assert(!vfs_read_watch_snapshot(&v,102000,rows)); /* no dangling stack pointer */
    fake_clock=false;
    puts("PASS fx-q1freeze private FAT reader watchdog: exact 2 s threshold, task/site/bytes, no drive hold, namespace try-lock, removal on completion");
    /* Exact release threshold and bounded name copy, including a context
     * temporarily suppressed for uncancellable legacy reservation cleanup. */
    struct vfs_request diagnostic=writer_request;
    memset(diagnostic.task.name,'x',sizeof(diagnostic.task.name));
    memcpy(diagnostic.task.name,"abcdefghijklmno",15); diagnostic.task.id=43;
    diagnostic.operation="log_reserve";
    struct fs_read_evidence read_evidence={.bytes=28,.chain_steps=17};
    diagnostic.read_evidence=&read_evidence;
    fake_clock=true; clock_ms=1000;
    struct fs_request_scope scope; fs_request_enter(&scope,&diagnostic);
    vfs_lock(&v,1u<<3); assert(namespace_locks==1 && volume_locks==1);
    read_evidence.chain_steps+=3; clock_ms+=49; vfs_unlock(&v); assert(!threshold_holds && !namespace_locks && !volume_locks);
    vfs_lock(&v,1u<<3); read_evidence.chain_steps+=3; clock_ms+=50; vfs_unlock(&v); assert(threshold_holds==1);
    vfs_lock(&v,1u<<3); struct vfs_io_state io=vfs_io_begin_locked(&v);
    read_evidence.chain_steps+=3; clock_ms+=75; vfs_io_end_locked(&v,io); vfs_unlock(&v); assert(threshold_holds==2);
    fs_request_leave(&scope);
    /* Failed namespace admission has no lock to release; a cancelled volume
     * ticket must defer its captured wait until the namespace is dropped. */
    clock_ms=2000; fs_request_enter(&scope,&diagnostic);
    vfs_lock(&v,0); timeout_kind=1;
    assert(!pthread_create(&a,0,timeout_thread,0) && !pthread_join(a,0));
    vfs_unlock(&v); assert(timeout_records==1);
    vfs_lock(&v,1u<<2); io=vfs_io_begin_locked(&v); timeout_kind=2;
    assert(!pthread_create(&a,0,timeout_thread,0) && !pthread_join(a,0));
    vfs_io_end_locked(&v,io); vfs_unlock(&v); assert(timeout_records==2);
    timeout_kind=0; fs_request_leave(&scope); fake_clock=false;
    writer.request=waiter.request=0;
    assert(!vfs_close(&writer,handle) && !vfs_close(&peer,peer_handle));
    vfs_table_destroy(&writer); vfs_table_destroy(&waiter); vfs_table_destroy(&peer);
    assert(!vfs_detach(&v,2)); vfs_destroy(&v); assert(!volume.mounted); cache_destroy(&cache); free(disk);
    assert(!blk_request_pool_host_cleanup());
    puts("PASS f1-86 VFS real FAT/cache + slow device: exact holder/waiter fields, 49/50ms threshold, bounded names and calldown context; publication owns no namespace/volume locks");
    puts("PASS f1-86 admission errors: exact namespace/volume timeout snapshots, no publication under caller locks");
    return 0;
}
