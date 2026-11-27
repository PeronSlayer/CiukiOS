/* fx-q3stab: description slot publication (trial image d44cde08, upd12l).
 * The storage writer appending the network log panicked in identity_change
 * (vfs.c) reading d->node->volume of description slot 2 with refs != 0 and
 * node == NULL (eip c050bfb2, eax=0, esi=0x7e: the loop's countdown, slot 2).
 * identity_change runs inside a VFS_IO window with namespace released and
 * walked every slot of every drive on the claim that slots "cannot close or
 * reopen" meanwhile. That is false: other drives' opens/closes, a private
 * reader's final release (no reservation), and an open whose handle was
 * published before its create/truncate transaction (its undo then cleared a
 * slot that a teardown had already freed and another open reused, so that
 * owner's close took refs from 0 to UINT_MAX with node NULL).
 *
 *  1. The exact trial state (refs UINT_MAX, node NULL) during a write's
 *     identity callback and a raw-change expiry: no dereference, the fault
 *     is counted and reported (the old code faulted here).
 *  2. A table torn down by another task while its truncating open waits for
 *     a parked writer of the same file: the open's description was in the
 *     table before (so teardown waited for the other process's transaction
 *     and then closed a description still in use by the open); now the open
 *     owns it until it completes, teardown is prompt, the open fails EBADF,
 *     a reused slot stays its owner's and every slot and node is free.
 *  3. Exhaustion stress: churning opens/closes with the description table
 *     nearly full (EMFILE paths) while a writer keeps the identity walk busy.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include <assert.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sched.h>
#include <time.h>

static struct vfs space;
static struct fat_volume volume;
static struct block_cache cache;
static uint8_t disk[2880*512];
static pthread_mutex_t disk_lock=PTHREAD_MUTEX_INITIALIZER;
/* A data write parks in its unguarded cold partial-sector read, between
 * its transaction steps with nothing held (thread-local flag). */
static atomic_bool in_transfer, release_transfer;
static _Atomic uint64_t writer_lba=UINT64_MAX;
static _Thread_local bool transferring;

/* ---- report capture (vfs.c DIAG_LOG, weak under FS_HOST) ---- */
static pthread_mutex_t log_lock=PTHREAD_MUTEX_INITIALIZER;
static char fault_line[256];
static unsigned fault_lines;
void klog_periodic(const char *fmt,...) {
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strncmp(line,"[storage] vfs_description fault ",32)) return;
    pthread_mutex_lock(&log_lock); fault_lines++; snprintf(fault_line,sizeof(fault_line),"%s",line); pthread_mutex_unlock(&log_lock);
}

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

static struct vfs_table base_table, victim_table, other_table;
static int failures;
static void verdict(bool ok,const char *what) {
    printf("%s %s\n",ok ? "PASS" : "FAIL",what);
    if (!ok) failures++;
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
    assert(!vfs_table_init(&space,&base_table,2));
    put_file(&base_table,"C:/LOG.TXT",2048,0x4c);
    put_file(&base_table,"C:/Z.BIN",1024,0x5a);
    put_file(&base_table,"C:/HOG.BIN",512,0x48);
    for (unsigned i=0;i<6;i++) { char name[16]; snprintf(name,sizeof(name),"C:/F%u.BIN",i); put_file(&base_table,name,512,(uint8_t)(0x30+i)); }
    assert(!vfs_flush_drive(&base_table,2) && !cache.dirty_bytes);
    pthread_mutex_lock(&log_lock); fault_lines=0; fault_line[0]=0; pthread_mutex_unlock(&log_lock);
}
static unsigned live_descriptions(void) {
    unsigned n=0; vfs_lock(&space,0);
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (space.descriptions[i].refs) n++;
    vfs_unlock(&space); return n;
}
static unsigned live_nodes(void) {
    unsigned n=0; vfs_lock(&space,0);
    for (unsigned i=0;i<VFS_NODES;i++) if (space.nodes[i].refs) n++;
    vfs_unlock(&space); return n;
}
static uint32_t faults(void) {
    vfs_lock(&space,0); fs_lock_take(&space.identity_lock); uint32_t f=space.slot_faults;
    fs_lock_drop(&space.identity_lock); vfs_unlock(&space); return f;
}
static void teardown(bool clean) {
    vfs_table_destroy(&base_table);
    assert(!vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    assert(!cache_init(&cache,0) && !fat_mount(&volume,&cache,&dev,0,2880,true));
    if (clean) assert(!volume.readonly && !volume.repaired_lost);
    assert(!fat_unmount(&volume)); cache_destroy(&cache);
}

/* 1. The trial's slot during the storage writer's identity walk. */
static void broken_slot_scenario(void) {
    setup();
    int log=vfs_open(&base_table,"C:/LOG.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(log>=0);
    unsigned slot=5;
    vfs_lock(&space,0);
    assert(!space.descriptions[slot].refs);
    space.descriptions[slot].refs=UINT32_MAX; space.descriptions[slot].node=0; /* d44cde08: refs underflowed, node NULL */
    vfs_unlock(&space);
    uint8_t data[512]; memset(data,0x77,sizeof(data)); size_t done=0;
    int written=vfs_write(&base_table,log,data,sizeof(data),&done); /* FAT_ID_WRITE: identity_change walk */
    bool write_ok=!written && done==sizeof(data);
    uint32_t after_write=faults();
    /* A slot that is not free is never handed to a new open. */
    int other=vfs_open(&base_table,"C:/Z.BIN",VFS_READ,VFS_DENY_NONE,0); assert(other>=0);
    bool skipped=base_table.handles[other]!=&space.descriptions[slot];
    assert(!vfs_close(&base_table,other));
    vfs_raw_changed(&space,&volume); /* vfs_identity_expire walk */
    uint32_t after_expire=faults();
    char line[256]; pthread_mutex_lock(&log_lock); snprintf(line,sizeof(line),"%s",fault_line); unsigned lines=fault_lines; pthread_mutex_unlock(&log_lock);
    bool reported=lines==1 && strstr(line," slot=5 ") && strstr(line," refs=4294967295 ") && strstr(line," site=identity ");
    vfs_lock(&space,0); memset(&space.descriptions[slot],0,sizeof(space.descriptions[slot])); vfs_unlock(&space);
    int closed=vfs_close(&base_table,log); /* the raw change expired the identity */
    assert(!closed || closed==-FS_EIO);
    char text[512];
    snprintf(text,sizeof(text),"description slots: a live slot without a node (the trial's refs=UINT_MAX node=NULL) is skipped by the identity walk of a write and by expiry, counted once and reported once (write=%d faults=%u/%u reported=%d skipped=%d line=\"%s\")",
             write_ok,after_write,after_expire,reported,skipped,line);
    verdict(write_ok && after_write==1 && after_expire==1 && reported && skipped,text);
    teardown(false);
}

/* 2. Teardown from another task during an open that waits unturned. */
struct open_args { struct vfs_table *t; const char *path; unsigned flags; int result; };
static void *open_thread(void *arg) {
    struct open_args *a=arg; a->result=vfs_open(a->t,a->path,a->flags,VFS_DENY_NONE,0); return 0;
}
static int writer_handle, writer_error; static size_t writer_done;
static void *writer_thread(void *unused) {
    (void)unused; uint8_t data[512]; memset(data,0x89,sizeof(data));
    transferring=true; writer_error=vfs_write(&base_table,writer_handle,data,sizeof(data),&writer_done); transferring=false;
    return 0;
}
static atomic_bool destroyed;
static void *destroy_thread(void *unused) {
    (void)unused; vfs_table_destroy(&victim_table); atomic_store(&destroyed,true); return 0;
}
static bool open_waits(struct vfs_node *log_node,unsigned before) {
    /* Published while the open holds namespace; seen here only once it has
     * released it, i.e. inside its truncate transaction's wait for the
     * parked writer (wait_unturned on the identity's writer flag). */
    uint32_t limit=fs_now_ms()+5000;
    while ((int32_t)(fs_now_ms()-limit)<0) {
        unsigned n=0; vfs_lock(&space,0);
        for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (space.descriptions[i].refs && space.descriptions[i].node==log_node) n++;
        vfs_unlock(&space);
        if (n>before) return true;
        sched_yield();
    }
    return false;
}
static bool flag_within(atomic_bool *flag,unsigned ms) {
    uint32_t limit=fs_now_ms()+ms;
    while (!atomic_load(flag) && (int32_t)(fs_now_ms()-limit)<0) sched_yield();
    return atomic_load(flag);
}
static void teardown_scenario(void) {
    setup();
    assert(!vfs_table_init(&space,&victim_table,2) && !vfs_table_init(&space,&other_table,2));
    writer_handle=vfs_open(&base_table,"C:/LOG.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(writer_handle>=0);
    struct vfs_node *log_node=base_table.handles[writer_handle]->node;
    uint64_t position; assert(!vfs_seek(&base_table,writer_handle,1,VFS_SEEK_SET,&position)); /* partial sector */
    /* The writer parks between its steps with the identity's writer flag set. */
    cache_invalidate(&cache,&dev,false);
    atomic_store(&writer_lba,first_sector("LOG.TXT"));
    atomic_store(&in_transfer,false); atomic_store(&release_transfer,false);
    pthread_t w; assert(!pthread_create(&w,0,writer_thread,0)); await_flag(&in_transfer);
    /* The victim process truncates the same file: it waits for the writer. */
    struct open_args o={&victim_table,"C:/LOG.TXT",VFS_READ|VFS_WRITE|VFS_TRUNCATE,0};
    pthread_t ot; assert(!pthread_create(&ot,0,open_thread,&o));
    bool waiting=open_waits(log_node,1);
    /* The victim is torn down by another task meanwhile; it must not wait for
     * another process's transaction, nor take the open's description. */
    atomic_store(&destroyed,false);
    pthread_t dt; assert(!pthread_create(&dt,0,destroy_thread,0));
    bool prompt=flag_within(&destroyed,1000);
    int z=-1; struct vfs_description *zd=0; struct vfs_node *znode=0;
    if (prompt) {
        z=vfs_open(&other_table,"C:/Z.BIN",VFS_READ,VFS_DENY_NONE,0); assert(z>=0);
        zd=other_table.handles[z]; znode=zd->node;
    }
    atomic_store(&release_transfer,true);
    assert(!pthread_join(w,0) && !pthread_join(ot,0) && !pthread_join(dt,0));
    assert(!writer_error && writer_done==512);
    if (!prompt) { z=vfs_open(&other_table,"C:/Z.BIN",VFS_READ,VFS_DENY_NONE,0); assert(z>=0); zd=other_table.handles[z]; znode=zd->node; }
    /* The other owner's description is its own and reads its own file. */
    bool own=other_table.handles[z]==zd && zd->node==znode && zd->refs==1;
    uint8_t zbuf[1024]; size_t zdone=0;
    int zread=vfs_read(&other_table,z,zbuf,sizeof(zbuf),&zdone);
    bool content=!zread && zdone==sizeof(zbuf);
    for (unsigned i=0;content && i<sizeof(zbuf);i++) content=zbuf[i]==0x5a;
    bool refused=o.result==-FS_EBADF;
    assert(!vfs_close(&other_table,z) && !vfs_close(&base_table,writer_handle));
    vfs_table_destroy(&other_table);
    unsigned descs=live_descriptions(), nodes=live_nodes(); uint32_t f=faults();
    char text[512];
    snprintf(text,sizeof(text),"description slots: a table torn down by another task while its truncating open waits for a parked writer: teardown is prompt, the open's description never enters the dead table (EBADF), a reused slot stays its owner's, every slot and node is free (waiting=%d prompt=%d own=%d content=%d open=%d descriptions=%u nodes=%u faults=%u)",
             waiting,prompt,own,content,o.result,descs,nodes,f);
    verdict(waiting && prompt && own && content && refused && !descs && !nodes && !f,text);
    atomic_store(&writer_lba,UINT64_MAX);
    teardown(true);
}

/* 3. Exhaustion: churn with the description table nearly full. */
#define HOG_TABLES 2u
#define HOG_HANDLES 61u
#define CHURNERS 4u
static struct vfs_table hog_tables[HOG_TABLES], churn_tables[CHURNERS];
static atomic_bool stop;
static _Atomic unsigned churn_ops, churn_emfile, writer_ops;
static void *churn_thread(void *arg) {
    struct vfs_table *t=arg; unsigned seed=(unsigned)(uintptr_t)arg;
    int held[8]; unsigned count=0;
    while (!atomic_load(&stop)) {
        seed=seed*1103515245u+12345u;
        if (count<8 && (seed>>16)%3) {
            char name[16]; snprintf(name,sizeof(name),"C:/F%u.BIN",(seed>>8)%6);
            unsigned flags=(seed>>20)%5==0 ? VFS_READ|VFS_WRITE|VFS_TRUNCATE : VFS_READ;
            int h=vfs_open(t,name,flags,VFS_DENY_NONE,0);
            if (h>=0) held[count++]=h;
            else if (h==-FS_EMFILE) atomic_fetch_add(&churn_emfile,1);
            else assert(h==-FS_EBUSY || h==-FS_EACCES);
        } else if (count) assert(!vfs_close(t,held[--count]));
        atomic_fetch_add(&churn_ops,1);
    }
    while (count) assert(!vfs_close(t,held[--count]));
    return 0;
}
static void *log_thread(void *unused) {
    (void)unused; struct vfs_table t; assert(!vfs_table_init(&space,&t,2));
    int h=vfs_open(&t,"C:/LOG.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); assert(h>=0);
    uint8_t data[512]; memset(data,0x6c,sizeof(data)); uint64_t position;
    while (!atomic_load(&stop)) {
        size_t done=0; assert(!vfs_seek(&t,h,0,VFS_SEEK_SET,&position));
        assert(!vfs_write(&t,h,data,sizeof(data),&done) && done==sizeof(data));
        atomic_fetch_add(&writer_ops,1);
    }
    assert(!vfs_close(&t,h)); vfs_table_destroy(&t); return 0;
}
static void exhaustion_scenario(void) {
    setup();
    for (unsigned i=0;i<HOG_TABLES;i++) {
        assert(!vfs_table_init(&space,&hog_tables[i],2));
        for (unsigned h=0;h<HOG_HANDLES;h++) assert(vfs_open(&hog_tables[i],"C:/HOG.BIN",VFS_READ,VFS_DENY_NONE,0)>=0);
    }
    for (unsigned i=0;i<CHURNERS;i++) assert(!vfs_table_init(&space,&churn_tables[i],2));
    atomic_store(&stop,false); atomic_store(&churn_ops,0); atomic_store(&churn_emfile,0); atomic_store(&writer_ops,0);
    pthread_t w,c[CHURNERS]; assert(!pthread_create(&w,0,log_thread,0));
    for (unsigned i=0;i<CHURNERS;i++) assert(!pthread_create(&c[i],0,churn_thread,&churn_tables[i]));
    struct timespec pause={1,500000000}; nanosleep(&pause,0);
    atomic_store(&stop,true);
    assert(!pthread_join(w,0)); for (unsigned i=0;i<CHURNERS;i++) assert(!pthread_join(c[i],0));
    for (unsigned i=0;i<CHURNERS;i++) vfs_table_destroy(&churn_tables[i]);
    for (unsigned i=0;i<HOG_TABLES;i++) vfs_table_destroy(&hog_tables[i]);
    unsigned descs=live_descriptions(), nodes=live_nodes(); uint32_t f=faults();
    char text[512];
    snprintf(text,sizeof(text),"description slots: opens/closes with the table nearly full (EMFILE) while a writer keeps the identity walk busy: no fault, every slot and node free afterwards (ops=%u emfile=%u writes=%u descriptions=%u nodes=%u faults=%u)",
             atomic_load(&churn_ops),atomic_load(&churn_emfile),atomic_load(&writer_ops),descs,nodes,f);
    verdict(atomic_load(&churn_emfile)>0 && atomic_load(&writer_ops)>0 && !descs && !nodes && !f,text);
    teardown(true);
}

int main(void) {
    setvbuf(stdout,0,_IOLBF,0);
    broken_slot_scenario();
    teardown_scenario();
    exhaustion_scenario();
    if (failures) { printf("FAIL description slots: %d scenario(s)\n",failures); return 1; }
    puts("PASS description slots: slots are published and retired atomically for every walker; no broken slot is dereferenced");
    return 0;
}
