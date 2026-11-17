/* fx-safefirst: every wait caused by an in-flight open-file read, or by the
 * publication gate that waits for it, names its holder for priority
 * inheritance (f1-98 fs_depend), and the holder releases the edge when it
 * leaves. QEMU acc-safe-restart-shutdown (image 080f5cac): the idle-class
 * UNIFIED.IMG check was preempted inside a 64 KiB read of C:, the OWNER
 * COMMIT truncate (PID 1) and the boot-log write waited in their
 * publication guard for readers==0 naming nobody, and their polling kept
 * the CPU busy: the reader never ran again, first-boot provisioning never
 * committed and every later C: operation queued behind the gate. The host
 * has no scheduler; it checks the edges the kernel turns into inheritance
 * (sync.c ksync_depend), which the old code never created.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sched.h>

static struct vfs space;
static struct fat_volume volume;
static struct block_cache cache;
static uint8_t disk[2880*512];
static pthread_mutex_t disk_lock=PTHREAD_MUTEX_INITIALIZER;
/* The reader parks in its device read of stall_lba; a writer (thread-local
 * flag) parks in its unguarded cold partial-sector read of writer_lba. */
static atomic_bool read_armed, in_read, release_read, in_transfer, release_transfer;
static _Atomic uint64_t stall_lba, writer_lba=UINT64_MAX;
static _Thread_local bool transferring;

static void await_flag(atomic_bool *flag) {
    uint32_t limit=fs_now_ms()+10000;
    while (!atomic_load(flag)) { assert((int32_t)(fs_now_ms()-limit)<0); sched_yield(); }
}
static int rd(struct blkdev *d,uint64_t lba,uint32_t n,void *out) {
    assert(!blkdev_range(d,lba,n));
    uint64_t parked=atomic_load(&writer_lba);
    if (transferring && lba<=parked && parked-lba<n && !atomic_load(&release_transfer)) {
        atomic_store(&in_transfer,true); await_flag(&release_transfer);
    }
    uint64_t stall=atomic_load(&stall_lba);
    if (!transferring && atomic_load(&read_armed) && lba<=stall && stall<lba+n) {
        atomic_store(&read_armed,false); atomic_store(&in_read,true); await_flag(&release_read);
    }
    pthread_mutex_lock(&disk_lock); memcpy(out,disk+lba*512,n*512); pthread_mutex_unlock(&disk_lock); return 0;
}
static int wr(struct blkdev *d,uint64_t lba,uint32_t n,const void *in) {
    assert(!blkdev_range(d,lba,n));
    pthread_mutex_lock(&disk_lock); memcpy(disk+lba*512,in,n*512); pthread_mutex_unlock(&disk_lock); return 0;
}
static int flush(struct blkdev *d) { (void)d; return 0; }
static struct blkdev dev={.read=rd,.write=wr,.flush=flush,.capacity=2880,
    .sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED};
static void format(void) {
    memset(disk,0,sizeof(disk)); disk[0]=0xeb; disk[1]=0x3c; disk[2]=0x90;
    fs_wr16(disk+11,512); disk[13]=1; fs_wr16(disk+14,1); disk[16]=2;
    fs_wr16(disk+17,224); fs_wr16(disk+19,2880); disk[21]=0xf0;
    fs_wr16(disk+22,9); fs_wr16(disk+510,0xaa55);
    for (unsigned f=0;f<2;f++) { uint8_t *fat=disk+(1+f*9)*512; fat[0]=0xf0; fat[1]=fat[2]=0xff; }
}

/* ---- f1-98 edge observer (fs_port.c host fs_depend) ---- */
#define EDGES 65536u
struct edge { uintptr_t waiter, holder; const void *object; };
static pthread_mutex_t edge_lock=PTHREAD_MUTEX_INITIALIZER;
static struct edge edges[EDGES];
static unsigned edge_count;
struct release { uintptr_t holder; const void *object; };
static struct release releases[EDGES];
static unsigned release_count;
void fs_host_depend(uintptr_t holder,const void *object,unsigned reason) {
    (void)reason;
    if (!holder) return;
    pthread_mutex_lock(&edge_lock);
    uintptr_t self=fs_task_token(); bool known=false;
    for (unsigned i=0;i<edge_count && !known;i++)
        known=edges[i].waiter==self && edges[i].holder==holder && edges[i].object==object;
    if (!known && edge_count<EDGES) edges[edge_count++]=(struct edge){self,holder,object};
    pthread_mutex_unlock(&edge_lock);
}
void fs_host_depend_release(const void *object) {
    pthread_mutex_lock(&edge_lock);
    uintptr_t self=fs_task_token(); bool known=false;
    for (unsigned i=0;i<release_count && !known;i++) known=releases[i].holder==self && releases[i].object==object;
    if (!known && release_count<EDGES) releases[release_count++]=(struct release){self,object};
    pthread_mutex_unlock(&edge_lock);
}
static void edges_reset(void) {
    pthread_mutex_lock(&edge_lock); edge_count=release_count=0; pthread_mutex_unlock(&edge_lock);
}
static bool edge_seen(uintptr_t waiter,uintptr_t holder,const void *object) {
    pthread_mutex_lock(&edge_lock); bool seen=false;
    for (unsigned i=0;i<edge_count && !seen;i++)
        seen=edges[i].waiter==waiter && edges[i].holder==holder && edges[i].object==object;
    pthread_mutex_unlock(&edge_lock); return seen;
}
static bool release_seen(uintptr_t holder,const void *object) {
    pthread_mutex_lock(&edge_lock); bool seen=false;
    for (unsigned i=0;i<release_count && !seen;i++) seen=releases[i].holder==holder && releases[i].object==object;
    pthread_mutex_unlock(&edge_lock); return seen;
}
/* Bounded: the old code never names the reader, so this returns false
 * after 3 s instead of waiting with the gate closed. */
static bool edge_wait(_Atomic uintptr_t *waiter,uintptr_t holder,const void *object) {
    uint32_t limit=fs_now_ms()+3000;
    while ((int32_t)(fs_now_ms()-limit)<0) {
        uintptr_t w=atomic_load(waiter);
        if (w && edge_seen(w,holder,object)) return true;
        sched_yield();
    }
    return false;
}
static bool gate_wait(void) {
    uint32_t limit=fs_now_ms()+3000; bool gated=false;
    while (!gated && (int32_t)(fs_now_ms()-limit)<0) {
        vfs_lock(&space,0); gated=space.publish_waiting[2]!=0; vfs_unlock(&space); sched_yield();
    }
    return gated;
}

/* ---- tasks ---- */
static struct vfs_table reader_table, writer_table, second_table;
static _Atomic uintptr_t reader_token, writer_token, second_token;
static int reader_handle, writer_handle, second_handle, reader_error, writer_error, second_error;
static uint8_t reader_buf[2048], second_buf[512];
static size_t reader_done, second_done, writer_done_bytes;
static atomic_bool writer_done, second_done_flag;
static unsigned writer_kind;
enum { W_WRITE, W_MKDIR, W_DELETE, W_TRUNCATE };
static void *reader_thread(void *unused) {
    (void)unused; atomic_store(&reader_token,fs_task_token());
    reader_error=vfs_read(&reader_table,reader_handle,reader_buf,sizeof(reader_buf),&reader_done);
    return 0;
}
static void *writer_thread(void *unused) {
    (void)unused; atomic_store(&writer_token,fs_task_token());
    if (writer_kind==W_WRITE) {
        /* The boot log's write / OWNER COMMIT: a data transaction admitted
         * before the reader, parked between its steps (no reservation). */
        uint8_t data[512]; memset(data,0x89,sizeof(data));
        transferring=true;
        writer_error=vfs_write(&writer_table,writer_handle,data,sizeof(data),&writer_done_bytes);
        transferring=false;
    } else if (writer_kind==W_MKDIR) writer_error=vfs_mkdir(&writer_table,"C:/NEWDIR",0);
    else if (writer_kind==W_DELETE) writer_error=vfs_delete(&writer_table,"C:/VICTIM.BIN");
    else {
        int h=vfs_open(&writer_table,"C:/LOG.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);
        writer_error=h<0 ? h : vfs_truncate(&writer_table,h,0);
        if (h>=0) { int c=vfs_close(&writer_table,h); if (!writer_error) writer_error=c; }
    }
    atomic_store(&writer_done,true); return 0;
}
/* A second open-file read: of another file (gated) or of the reader's own
 * shared description (busy offset, another thread of the same process). */
static struct vfs_table *second_from=&second_table;
static void *second_thread(void *unused) {
    (void)unused; atomic_store(&second_token,fs_task_token());
    second_error=vfs_read(second_from,second_handle,second_buf,sizeof(second_buf),&second_done);
    atomic_store(&second_done_flag,true); return 0;
}

static void put_file(struct vfs_table *t,const char *path,unsigned bytes,uint8_t fill) {
    int h=vfs_open(t,path,VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(h>=0);
    uint8_t data[512]; memset(data,fill,sizeof(data));
    for (unsigned at=0;at<bytes;at+=512) { size_t done=0; assert(!vfs_write(t,h,data,512,&done) && done==512); }
    assert(!vfs_commit(t,h) && !vfs_close(t,h));
}
static uint64_t first_sector(const char *name) {
    struct fat_entry e; assert(!fat_lookup(&volume,0,name,&e) && e.first>=2);
    return volume.data_sector+(uint64_t)(e.first-2)*volume.spc;
}
static void setup(void) {
    format(); assert(!cache_init(&cache,0) && !fat_mount(&volume,&cache,&dev,0,2880,true));
    vfs_init(&space); assert(!vfs_attach(&space,2,&volume));
    assert(!vfs_table_init(&space,&reader_table,2) && !vfs_table_init(&space,&writer_table,2) &&
           !vfs_table_init(&space,&second_table,2));
    put_file(&writer_table,"C:/UNIFIED.IMG",4096,0x55);
    put_file(&writer_table,"C:/OTHER.BIN",1024,0x66);
    put_file(&writer_table,"C:/VICTIM.BIN",1024,0x77);
    put_file(&writer_table,"C:/LOG.TXT",1024,0x4c);
    assert(!vfs_flush_drive(&writer_table,2) && !cache.dirty_bytes);
    reader_handle=vfs_open(&reader_table,"C:/UNIFIED.IMG",VFS_READ,VFS_DENY_WRITE,0); assert(reader_handle>=0);
    second_handle=vfs_open(&second_table,"C:/OTHER.BIN",VFS_READ,VFS_DENY_NONE,0); assert(second_handle>=0);
    writer_handle=vfs_open(&writer_table,"C:/LOG.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(writer_handle>=0);
    uint64_t position; assert(!vfs_seek(&writer_table,writer_handle,1,VFS_SEEK_SET,&position)); /* partial sector */
    atomic_store(&stall_lba,first_sector("UNIFIED.IMG"));
    atomic_store(&writer_lba,UINT64_MAX);
    edges_reset();
    atomic_store(&reader_token,0); atomic_store(&writer_token,0); atomic_store(&second_token,0);
    atomic_store(&writer_done,false); atomic_store(&second_done_flag,false);
    atomic_store(&in_transfer,false); atomic_store(&release_transfer,false);
    reader_error=writer_error=second_error=0; reader_done=second_done=writer_done_bytes=0;
}
/* The background check parks inside its device read (readers[C]==1). */
static pthread_t park_reader(void) {
    atomic_store(&in_read,false); atomic_store(&release_read,false); atomic_store(&read_armed,true);
    pthread_t r; assert(!pthread_create(&r,0,reader_thread,0)); await_flag(&in_read);
    vfs_lock(&space,0); assert(space.readers[2]==1); vfs_unlock(&space);
    return r;
}
/* W_WRITE: the writer is admitted first and parks in its unguarded cold
 * read with nothing held (as the OWNER and boot-log transactions do
 * between steps); the reader is admitted meanwhile; released, the writer's
 * publication step meets the in-flight read in its guard. */
static pthread_t start_writer(void) {
    pthread_t w=0;
    if (writer_kind==W_WRITE) {
        atomic_store(&writer_lba,first_sector("LOG.TXT"));
        assert(!pthread_create(&w,0,writer_thread,0)); await_flag(&in_transfer);
        vfs_lock(&space,0); assert(!space.mutating && !space.reserved && !space.publish_waiting[2]); vfs_unlock(&space);
    }
    return w;
}
static void release_writer(pthread_t *w) {
    if (writer_kind==W_WRITE) atomic_store(&release_transfer,true);
    else assert(!pthread_create(w,0,writer_thread,0));
}
static void finish(pthread_t r) {
    atomic_store(&release_read,true); assert(!pthread_join(r,0));
    assert(!reader_error && reader_done==sizeof(reader_buf));
    for (unsigned i=0;i<sizeof(reader_buf);i++) assert(reader_buf[i]==0x55);
}
static void teardown(void) {
    atomic_store(&writer_lba,UINT64_MAX);
    assert(!vfs_close(&reader_table,reader_handle) && !vfs_close(&second_table,second_handle) &&
           !vfs_close(&writer_table,writer_handle));
    vfs_table_destroy(&reader_table); vfs_table_destroy(&writer_table); vfs_table_destroy(&second_table);
    assert(!vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    assert(!cache_init(&cache,0) && !fat_mount(&volume,&cache,&dev,0,2880,true));
    assert(!volume.readonly && !volume.repaired_lost);
    assert(!fat_unmount(&volume)); cache_destroy(&cache);
}

static int failures;
static void verdict(bool ok,const char *what) {
    printf("%s %s\n",ok ? "PASS" : "FAIL",what);
    if (!ok) failures++;
}
/* 1.-4. A publication step (guard) or an incompatible ticket waits for the
 * in-flight read: it names the reader; the reader releases the edge. */
static void writer_scenario(unsigned kind,const char *what) {
    setup(); writer_kind=kind;
    cache_invalidate(&cache,&dev,false); /* both the log and the image cold */
    pthread_t w=start_writer();
    pthread_t r=park_reader();
    release_writer(&w);
    bool named=edge_wait(&writer_token,atomic_load(&reader_token),&space.readers[2]);
    bool gated=kind==W_WRITE ? gate_wait() : true;
    bool waited=!atomic_load(&writer_done);
    finish(r); assert(!pthread_join(w,0));
    assert(!writer_error && (kind!=W_WRITE || writer_done_bytes==512));
    bool released=release_seen(atomic_load(&reader_token),&space.readers[2]);
    vfs_lock(&space,0); bool clear=!space.readers[2] && !space.publish_waiting[2] && !space.gate_token[2]; vfs_unlock(&space);
    char line[320];
    snprintf(line,sizeof(line),"reader inheritance: %s waits for the parked idle-class read and lends it its priority (named=%d gated=%d waited=%d released=%d clear=%d)",
             what,named,gated,waited,released,clear);
    verdict(named && gated && waited && released && clear,line);
    teardown();
}
/* 5. The publication step of 1. gates admission; a second (foreground)
 * reader of another file waits for that step and lends to it, which lends
 * to the parked reader (the kernel donation is transitive). */
static void gate_scenario(void) {
    setup(); writer_kind=W_WRITE;
    cache_invalidate(&cache,&dev,false); /* both the log and the image cold */
    pthread_t w=start_writer();
    pthread_t r=park_reader();
    release_writer(&w);
    bool step_named=edge_wait(&writer_token,atomic_load(&reader_token),&space.readers[2]);
    bool gated=gate_wait();
    pthread_t s; assert(!pthread_create(&s,0,second_thread,0));
    bool reader_named=edge_wait(&second_token,atomic_load(&writer_token),&space.gate_token[2]);
    bool held=!atomic_load(&second_done_flag);
    finish(r); assert(!pthread_join(w,0) && !pthread_join(s,0));
    assert(!writer_error && writer_done_bytes==512 && !second_error && second_done==sizeof(second_buf));
    for (unsigned i=0;i<sizeof(second_buf);i++) assert(second_buf[i]==0x66);
    bool released=release_seen(atomic_load(&writer_token),&space.gate_token[2]);
    vfs_lock(&space,0); bool clear=!space.publish_waiting[2] && !space.gate_token[2]; vfs_unlock(&space);
    char line[320];
    snprintf(line,sizeof(line),"reader inheritance: a reader held back by the publication gate lends to the gating step, the step to the parked read (step=%d gated=%d reader=%d held=%d released=%d clear=%d)",
             step_named,gated,reader_named,held,released,clear);
    verdict(step_named && gated && reader_named && held && released && clear,line);
    teardown();
}
/* 6. Shared-offset read of the same description from another thread of the
 * same process: it waits for the description's in-flight read and lends
 * to that reader. */
static void shared_scenario(void) {
    setup();
    cache_invalidate(&cache,&dev,false);
    pthread_t r=park_reader();
    int saved=second_handle;
    second_from=&reader_table; second_handle=reader_handle;
    pthread_t s; assert(!pthread_create(&s,0,second_thread,0));
    bool named=edge_wait(&second_token,atomic_load(&reader_token),&space.readers[2]);
    bool held=!atomic_load(&second_done_flag);
    finish(r); assert(!pthread_join(s,0));
    assert(!second_error && second_done==sizeof(second_buf));
    for (unsigned i=0;i<sizeof(second_buf);i++) assert(second_buf[i]==0x55);
    second_from=&second_table; second_handle=saved;
    char line[320];
    snprintf(line,sizeof(line),"reader inheritance: a second read of the busy shared description lends to its in-flight reader (named=%d held=%d)",named,held);
    verdict(named && held,line);
    teardown();
}

int main(void) {
    setvbuf(stdout,0,_IOLBF,0);
    writer_scenario(W_WRITE,"a data publication step (boot-log write / OWNER COMMIT guard path of the trace)");
    writer_scenario(W_MKDIR,"a namespace step (mkdir)");
    writer_scenario(W_DELETE,"an incompatible metadata ticket (delete)");
    writer_scenario(W_TRUNCATE,"a truncate ticket");
    gate_scenario();
    shared_scenario();
    if (failures) { printf("FAIL reader inheritance: %d scenario(s)\n",failures); return 1; }
    puts("PASS reader inheritance: every wait for an in-flight read or its gate names a holder, every holder releases");
    return 0;
}
