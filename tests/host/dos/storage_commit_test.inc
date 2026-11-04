/* Amendment 1: live IFS -> private FAT -> production VM provider -> journal
 * -> outer VFS/FAT/cache; deterministic slow transport and mirror interleave.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/vm/dos_unified_ifs.h"
#include "../../../src/kernel/vm/dos_storage_request.h"
struct blkdev *durability_provider_open(struct vfs *,const struct dos_save_identity *);
struct dos_save *durability_provider_save(void);
void durability_provider_close(void);
int durability_provider_orderly_close(void);
void durability_provider_bind(struct dos_file_volume *);
void durability_provider_buffer(void);
void durability_provider_due(void);
void durability_provider_poll(void);
static struct dos_file_volume *commit_volume;
static struct dos_unified commit_unified;
static struct dfv2_ifs commit_ifs;
static struct dfv2_backend commit_backend;
static bool commit_large_inner;
struct dos_file_volume *durability_teardown_volume(void);
static bool commit_teardown_runtime;
static void commit_pending_sector(void) {
    /* BIOS writes share this provider. Leave a pending tail after FAT's own
     * publication barriers so the following file commit must reach media. */
    uint8_t sector[512]; memset(sector,0x73,sizeof(sector));
    struct blkdev *p=commit_volume->provider; OK(p->write(p,7000,1,sector));
    assert(durability_provider_save()->pending);
}
static uint32_t commit_frontier;
static void commit_setup(void) {
    commit_frontier=0; /* a fresh format has no committed journal */
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    if (commit_large_inner) {
        /* Sparse 64 MiB FAT16 disk; the 4 MiB base contains its metadata,
         * and the production provider supplies zeros beyond base EOF. */
        base_disk[13]=8; fs_wr16(base_disk+19,0); fs_wr32(base_disk+32,131072);
        memcpy(base_disk+43,"NO NAME    ",11);
        fs_wr16(base_disk+22,65); memset(base_disk+512,0,sizeof(base_disk)-512);
        for (unsigned i=0;i<2;i++) {
            fs_wr16(base_disk+(1+i*65)*512,0xfff8); fs_wr16(base_disk+(1+i*65)*512+2,0xffff);
        }
    }
    physical_stopped=false; physical_cut_at=0;
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=system_disk};
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
    int base=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(base>=0);
    size_t done=0; OK(vfs_write(&table,base,base_disk,sizeof(base_disk),&done)); assert(done==sizeof(base_disk));
    OK(vfs_commit(&table,base)); OK(vfs_close(&table,base));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *provider=durability_provider_open(&space,&id);
    durability_provider_buffer();
    commit_volume=commit_teardown_runtime ? durability_teardown_volume() : calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,provider,true));
    durability_provider_bind(commit_volume);
}
/* fx-copyrace3: the committed frontier at every abandon. Each reopen's
 * replay must validate at least that much: every committed byte replays
 * whatever drain, defer, unwind, retry or cut preceded the power loss. */
static void commit_abandon(void) {
    /* Drop ownership without a private/outer FAT flush or journal seal. */
    commit_frontier=durability_provider_save()->committed;
    commit_volume->table.request=0; commit_volume->fat.readonly=true;
    if (commit_volume->table_ready) vfs_table_destroy(&commit_volume->table);
    commit_volume->table_ready=false;
    struct blkdev *mounted_dev=commit_volume->provider;
    OK(dos_file_volume_discard(commit_volume)); assert(!mounted_dev->fat_window); free(commit_volume);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
}
static void commit_reopen(void) {
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *provider=durability_provider_open(&space,&id);
    if (durability_provider_save()->committed<commit_frontier)
        fprintf(stderr,"fx-copyrace3: replay validated %u of %u committed journal bytes\n",
                durability_provider_save()->committed,commit_frontier);
    assert(durability_provider_save()->committed>=commit_frontier); commit_frontier=0;
    durability_provider_buffer();
    commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,provider,true));
    durability_provider_bind(commit_volume);
    assert(!commit_volume->fat.readonly && !(commit_volume->fat.ro_reasons&FAT_RO_COPIES));
}
static void commit_ifs_start(void) {
    memset(durability_guest,0,sizeof(durability_guest)); memset(&commit_unified,0,sizeof(commit_unified));
    commit_unified.bound=true;
    commit_unified.layout.sda=(struct dos_file_far){0,0x8000};
    commit_unified.layout.sft_count=1; commit_unified.layout.slot[0]=(struct dos_file_far){0,0x8200};
    struct dos_file_ops ops={.check=durability_check,.read=durability_read,.write=durability_write,
        .release=durability_release,.wall=durability_wall,.monitor=durability_wall,.pause=durability_pause};
    dfv2_ifs_init(&commit_ifs,&commit_unified,&ops,0,1,1);
    OK(dfv2_ifs_map(&commit_ifs,2,&commit_volume->table,2,false));
    commit_ifs.active=true; commit_ifs.owned=1u<<2; dfv2_ifs_backend(&commit_ifs,&commit_backend);
    strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\SLOW.DAT");
    fs_wr16(durability_guest+0x82000,1);
    fs_wr16(durability_guest+0x82000+2,2); /* read/write */
    fs_wr16(durability_guest+0x82000+0x31,0x2000);
    fs_wr16(durability_guest+0x80000+DFV2_SDA_DTA,0x800);
    fs_wr16(durability_guest+0x80000+DFV2_SDA_DTA+2,0x5000);
    memset(durability_guest+0x50800,0x5a,512);
}
static struct dfv2_call commit_ifs_call(unsigned sub,unsigned cx,bool retry,struct dfv2_critical *critical) {
    struct dfv2_call k={.ax=(uint16_t)(0x1100|sub),.cx=(uint16_t)cx,.es=0x8200,.flags=0x202,.retry=retry};
    *critical=(struct dfv2_critical){0};
    assert(commit_backend.request(commit_backend.arg,DFV2_ROLE_LOCAL,&k,critical)==DOS_FILE_DONE);
    return k;
}
static _Atomic bool commit_lock_held;
static _Atomic uint64_t commit_lock_until;
static void *commit_lock_holder(void *arg) {
    struct vfs *v=arg; fs_lock_take(&v->lock); commit_lock_held=true;
    while (durability_clock<commit_lock_until) sched_yield();
    fs_lock_drop(&v->lock); return 0;
}
static void slow_commit_tests(void) {
    commit_setup(); commit_ifs_start(); struct dfv2_critical c;
    struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    k=commit_ifs_call(0x09,512,false,&c); assert(!(k.flags&1) && k.cx==512);
    commit_pending_sector();
    /* FreeDOS's FCB/5701h close also publishes the SFT timestamp. */
    fs_wr16(durability_guest+0x82000+5,fs_rd16(durability_guest+0x82000+5)|0x4000);
    fs_wr16(durability_guest+0x82000+0x0f,0x5821);
    unsigned flushes=durability_slow_flushes;
    uint64_t start=durability_clock; durability_slow_flush_us=2500000;
    k=commit_ifs_call(0x06,0,false,&c);
    struct dos_save *s=durability_provider_save();
    if (durability_clock-start!=2500000 || durability_slow_flushes!=flushes+1)
        fprintf(stderr,"slow close elapsed=%llu flushes=%u ax=%u flags=%x critical=%u failed=%u pending=%u ro=%u\n",
            (unsigned long long)(durability_clock-start),durability_slow_flushes-flushes,k.ax,k.flags,c.raise,s->failed,s->pending,commit_volume->fat.readonly);
    assert(durability_clock-start==2500000 && durability_slow_flushes==flushes+1);
    assert(!(k.flags&1) && !c.raise && !commit_ifs.file[0].used);
    assert(!s->failed && !s->readonly && !s->pending && !s->sealed);
    /* fx-dosvm-beta1: a close has no budget; its storage scope adds none. */
    assert(commit_ifs.request.deadline==UINT64_MAX && !commit_ifs.request.deadline_at && commit_ifs.stats.slow==1);
    assert(!fs_request_current()); commit_abandon(); commit_reopen();
    char payload[513]; memset(payload,0x5a,512); payload[512]=0;
    /* read_file's small buffer is deliberately not used for this payload. */
    int fd=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(fd>=0);
    char got[512]; size_t done=0; OK(vfs_read(&commit_volume->table,fd,got,sizeof(got),&done));
    assert(done==512 && !memcmp(got,payload,512)); OK(vfs_close(&commit_volume->table,fd));
    commit_abandon();
    puts("PASS slow unified close: timestamp publication, 2.5 s outer cache barrier, production VM provider/journal/FAT/VFS, committed writable reopen");

    /* fx-dosvm-beta1: storage admission waits however long the namespace
     * stays held (45 s, past fx-wgate's 30 s budget that raised INT 24h):
     * the close commits, with no INT 24h and no write protection. */
    commit_setup(); commit_ifs_start();
    k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    k=commit_ifs_call(0x09,512,false,&c); assert(!(k.flags&1));
    commit_lock_until=durability_clock+45000000; commit_lock_held=false;
    pthread_t holder; assert(!pthread_create(&holder,0,commit_lock_holder,commit_volume->table.vfs));
    while (!commit_lock_held) sched_yield();
    start=durability_clock; k=commit_ifs_call(0x06,0,false,&c);
    commit_lock_until=0; assert(!pthread_join(holder,0));
    s=durability_provider_save();
    assert(!(k.flags&1) && !c.raise && !commit_ifs.file[0].used && !commit_ifs.retry.armed);
    assert(durability_clock-start>=45000000 && commit_ifs.stats.slow==1 && !commit_ifs.stats.critical);
    assert(!s->failed && !s->readonly && !s->pending);
    assert(!fs_request_current()); commit_abandon();
    puts("PASS fx-dosvm-beta1 close admission: namespace held 45 s waits and commits, no INT24, no write protection");

    /* Legacy DOS request paths must retain time for mirror()/close too. */
    for (unsigned kind=0;kind<5;kind++) {
        commit_setup(); struct dos_file *d=calloc(1,sizeof(*d)); assert(d); durability_bind(d,commit_volume);
        strcpy((char *)durability_guest+0x50100,"C:\\LEGACY.DAT");
        memset(durability_guest+0x50800,0x5a,512);
        if (kind==4) {
            uint8_t *b=durability_guest+0x50400; b[0]=3; memcpy(b+1,"LEGACY  DAT",11);
            (void)durability_call(d,0x1600,0,0,0x400); (void)durability_call(d,0x1a00,0,0,0x800);
            (void)durability_call(d,0x1500,0,0,0x400);
            fs_wr16(b+20,0x5821); /* changed FCB timestamp: publication can flush */
            durability_slow_flush_us=2500000; (void)durability_call(d,0x1000,0,0,0x400);
        } else {
            unsigned h=kind==3 ? durability_call(d,0x6c00,0x4042,0,0x12).ax : durability_call(d,0x3c00,0,0,0x100).ax;
            (void)durability_call(d,0x4000,h,512,0x800); commit_pending_sector();
            durability_slow_flush_us=2500000;
            (void)durability_call(d,kind==0 ? 0x3e00 : kind==1 ? 0x0d00 : kind==2 ? 0x6800 : 0x4000,h,0,0);
        }
        s=durability_provider_save(); assert(!durability_slow_flush_us && !s->pending && !s->failed && !s->readonly);
        dos_file_cancel(d); free(d); commit_abandon();
    }
    puts("PASS slow DOS commits: written close, 0Dh, 68h, 6Ch and timestamped FCB close keep their post-storage DOS budget");
}

static pthread_mutex_t mirror_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mirror_event=PTHREAD_COND_INITIALIZER;
static bool mirror_armed,mirror_paused,mirror_resume;
static unsigned mirror_interrupt;
static bool mirror_cancelled;
static bool mirror_cancel(void *arg) { (void)arg; return mirror_cancelled; }
static int (*mirror_write_next)(struct blkdev *,uint64_t,uint32_t,const void *);
static int mirror_write(struct blkdev *dev,uint64_t lba,uint32_t count,const void *data) {
    int e=mirror_write_next(dev,lba,count,data);
    if (!e && mirror_interrupt && lba==1) {
        if (mirror_interrupt==1) durability_clock+=DOS_FILE_WRITE_BUDGET_US+1;
        else mirror_cancelled=true;
        mirror_interrupt=0;
    }
    pthread_mutex_lock(&mirror_lock);
    if (!e && mirror_armed && lba==1) {
        mirror_armed=false; mirror_paused=true; pthread_cond_broadcast(&mirror_event);
        while (!mirror_resume) pthread_cond_wait(&mirror_event,&mirror_lock);
    }
    pthread_mutex_unlock(&mirror_lock); return e;
}
static void *mirror_grow(void *arg) {
    struct dos_file_volume *v=arg;
    for (unsigned i=0;i<32;i++) {
        char path[40]; snprintf(path,sizeof(path),"C:\\GROW\\NEW%02u.DAT",i);
        int fd=vfs_open(&v->table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
        OK(vfs_close(&v->table,fd));
        pthread_mutex_lock(&mirror_lock); bool grew=mirror_paused; pthread_mutex_unlock(&mirror_lock);
        if (grew) return 0;
    }
    assert(0); return 0;
}
static int mirror_commit_fd;
static void *mirror_flush(void *arg) {
    struct dos_file_volume *v=arg;
    OK(mirror_commit_fd>=0 ? vfs_commit(&v->table,mirror_commit_fd) : dos_file_volume_flush(v)); return 0;
}
static void mirror_commit_once(bool explicit) {
    commit_setup(); OK(vfs_mkdir(&commit_volume->table,"C:\\GROW",0));
    mirror_commit_fd=explicit ? vfs_open(&commit_volume->table,"C:\\ANCHOR.DAT",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0) : -1;
    assert(!explicit || mirror_commit_fd>=0);
    for (unsigned i=0;i<14;i++) {
        char path[40]; snprintf(path,sizeof(path),"C:\\GROW\\F%02u.DAT",i);
        int fd=vfs_open(&commit_volume->table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
        OK(vfs_close(&commit_volume->table,fd));
    }
    OK(dos_file_volume_flush(commit_volume));
    struct blkdev *dev=commit_volume->provider;
    mirror_write_next=dev->write; dev->write=mirror_write;
    mirror_armed=true; mirror_paused=mirror_resume=false;
    pthread_t writer,flusher; assert(!pthread_create(&writer,0,mirror_grow,commit_volume));
    pthread_mutex_lock(&mirror_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=5;
    while (!mirror_paused) assert(!pthread_cond_timedwait(&mirror_event,&mirror_lock,&until));
    pthread_mutex_unlock(&mirror_lock);
    /* The first copy reached the journal and the second is still old. */
    uint8_t a[512],b[512]; struct dos_save *s=durability_provider_save();
    OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(memcmp(a,b,512));
    uint32_t frontier=s->committed;
    assert(!pthread_create(&flusher,0,mirror_flush,commit_volume));
    bool waiting=false; uint32_t start=fs_now_ms();
    while (!waiting && fs_now_ms()-start<5000) {
        struct vfs *private=commit_volume->table.vfs;
        vfs_lock(private,0);
        waiting=private->turn_waiters[2]!=0;
        if (waiting) assert(!(private->reserved&(1u<<2)));
        vfs_unlock(private);
        if (!waiting) { struct timespec delay={0,1000000}; nanosleep(&delay,0); }
    }
    assert(waiting && s->committed==frontier);
    pthread_mutex_lock(&mirror_lock); mirror_resume=true; pthread_cond_broadcast(&mirror_event); pthread_mutex_unlock(&mirror_lock);
    assert(!pthread_join(writer,0) && !pthread_join(flusher,0));
    OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(!memcmp(a,b,512));
    assert(!s->pending && !s->failed); commit_abandon(); commit_reopen();
    /* Ownership scan verified both complete mirrors; allocation still works. */
    write_file(&commit_volume->table,"C:\\GROW\\AFTER.DAT","writable after power cut");
    commit_abandon();
    puts(explicit ? "PASS explicit mirror interleave: commit waits for live writer between FAT copies; power-cut reopen agrees and stays writable" :
         "PASS lazy mirror interleave: directory growth paused between FAT copies, flush waits without reservations, power-cut reopen agrees and stays writable");
}
static void mirror_commit_test(void) {
    mirror_commit_once(false); mirror_commit_once(true);
}
static void interrupted_mirror_tests(void) {
    for (unsigned fault=1;fault<=2;fault++) for (unsigned retry=0;retry<4;retry++) {
        commit_setup();
        int fd=vfs_open(&commit_volume->table,"C:\\CUT.DAT",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
        struct blkdev *dev=commit_volume->provider;
        mirror_write_next=dev->write; dev->write=mirror_write;
        struct vfs_request request={.deadline=durability_clock+DOS_FILE_WRITE_BUDGET_US,
            .now=durability_wall,.pause=durability_pause,.cancelled=mirror_cancel};
        commit_volume->table.request=&request;
        mirror_cancelled=false; mirror_interrupt=fault;
        uint8_t a[512],b[512]; memset(a,0xa5,sizeof(a)); size_t done=0;
        struct fs_request_scope scope; fs_request_enter(&scope,&request);
        int e=vfs_write(&commit_volume->table,fd,a,sizeof(a),&done);
        fs_request_leave(&scope);
        if (e!=(fault==1 ? -VFS_ETIMEOUT : -VFS_ECANCELLED))
            fprintf(stderr,"mirror fault=%u retry=%u e=%d done=%zu armed=%u pending=%u\n",fault,retry,e,done,mirror_interrupt,commit_volume->fat.mirror_pending);
        assert(e==(fault==1 ? -VFS_ETIMEOUT : -VFS_ECANCELLED));
        assert(!mirror_interrupt && commit_volume->fat.mirror_pending && !commit_volume->fat.readonly);
        struct dos_save *s=durability_provider_save();
        assert(!s->failed && !s->readonly);
        uint32_t frontier=s->committed;
        fs_request_enter(&scope,&request);
        struct dos_storage_scope interrupted; dos_storage_enter(&interrupted,0);
        /* Even a lazy repair with an expired/cancelled storage scope cannot
         * commit the first copy alone. Retain it for another retry. */
        if (fault==1) durability_clock=interrupted.request.deadline;
        assert(dos_file_volume_flush(commit_volume)==e);
        unsigned deferred=lazy_defer_logs[1];
        durability_provider_due(); durability_provider_poll();
        assert(lazy_defer_logs[1]==deferred+1);
        /* The production supervisor observes the same incomplete mirror,
         * retains the old frontier and names why it cannot freeze it. */
        dos_storage_leave(&interrupted); fs_request_leave(&scope);
        assert(s->committed==frontier && commit_volume->fat.mirror_pending && !s->failed);
        commit_volume->table.request=0; mirror_cancelled=false;
        if (fault==1 && retry==0) {
            /* Start with a live storage scope, then expire it only after a
             * repair write actually reaches the journal, not at admission. */
            uint32_t cluster=commit_volume->fat.mirror_cluster;
            uint32_t value=commit_volume->fat.mirror_value;
            uint32_t generation=commit_volume->fat.mirror_generation;
            request.deadline=durability_clock+DOS_FILE_WRITE_BUDGET_US;
            fs_request_enter(&scope,&request); dos_storage_enter(&interrupted,0);
            mirror_interrupt=1;
            assert(dos_file_volume_flush(commit_volume)==-VFS_ETIMEOUT);
            dos_storage_leave(&interrupted); fs_request_leave(&scope);
            assert(!mirror_interrupt && commit_volume->fat.mirror_pending);
            assert(commit_volume->fat.mirror_cluster==cluster && commit_volume->fat.mirror_value==value &&
                commit_volume->fat.mirror_generation==generation);
            assert(s->committed==frontier && !s->failed && !s->readonly && !commit_volume->fat.readonly);
        }
        OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(memcmp(a,b,512));
        if (retry==0) {
            /* Another task must acquire the released turn and repair/commit
             * successfully after either an admission or actual write timeout. */
            pthread_t flusher; mirror_commit_fd=-1;
            assert(!pthread_create(&flusher,0,mirror_flush,commit_volume));
            assert(!pthread_join(flusher,0));
        }
        else if (retry==1) OK(vfs_commit(&commit_volume->table,fd));
        else if (retry==2) {
            OK(dos_file_volume_close(commit_volume)); /* unmount before seal */
            OK(dos_save_commit(s,true));
        }
        /* retry==3 cuts power before repair: only the prior frontier replays. */
        if (retry!=3) {
            assert(!commit_volume->fat.mirror_pending && !s->pending);
            OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(!memcmp(a,b,512));
        }
        commit_abandon(); commit_reopen();
        assert(!commit_volume->fat.readonly && !(commit_volume->fat.ro_reasons&FAT_RO_COPIES));
        s=durability_provider_save();
        OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(!memcmp(a,b,512));
        write_file(&commit_volume->table,"C:\\AFTER.DAT","writable after interrupted mirror");
        commit_abandon();
    }
    puts("PASS interrupted mirrors: timeout/cancellation after first copy; lazy, explicit, unmount/seal repair and pre-repair power cuts reopen with matching writable FATs");
    puts("PASS repair write timeout: intent and committed frontier retained; another task retries without deadlock; power-cut reopen has matching writable FATs");
}

struct budget_clock {
    uint64_t now, deadline;
    fs_lock gate;
    bool release_gate;
    unsigned flushes;
    struct cut_file *file;
};
static uint64_t budget_now(void *arg) { return ((struct budget_clock *)arg)->now; }
static void budget_pause(void *arg) {
    struct budget_clock *b=arg; b->now+=6000000;
    assert(b->release_gate); b->release_gate=false; fs_lock_drop(&b->gate);
}
static int budget_flush(void *arg) {
    struct budget_clock *b=arg; const struct vfs_request *r=fs_request_current();
    assert(r && r->storage && r->deadline==b->deadline);
    int e=fs_request_check(); if (e) return e;
    b->flushes++; b->now+=10000000;
    return fs_request_check();
}
static int budget_write(void *arg,uint32_t at,const void *data,unsigned n) {
    struct budget_clock *b=arg;
    int e=fs_request_check(); return e ? e : cut_write(b->file,at,data,n);
}
static void storage_budget_test(void) {
    struct cut_file *f=calloc(1,sizeof(*f)); assert(f);
    struct dos_save s={0}; struct dos_save_io io=cut_ops(f); struct dos_save_identity id=identity(1,'b');
    OK(dos_save_open(&s,&io,&id,0)); uint8_t sector[512]={0}; OK(dos_save_write(&s,7,sector));
    uint32_t frontier=s.committed;
    struct budget_clock b={.now=1000,.file=f,.release_gate=true}; fs_lock_init(&b.gate);
    struct vfs_request file={.deadline=2001000,.now=budget_now,.pause=budget_pause,.arg=&b};
    struct fs_request_scope ambient; fs_request_enter(&ambient,&file);
    struct dos_storage_scope storage; dos_storage_enter(&storage,&file); b.deadline=storage.request.deadline;
    fs_lock_take(&b.gate); OK(fs_lock_take_request(&b.gate,VFS_WAIT_PROVIDER)); fs_lock_drop(&b.gate);
    assert(b.now==6001000);
    /* Timestamp publication is nested under the same close request. */
    struct dos_storage_scope timestamp; dos_storage_enter(&timestamp,&file);
    b.now+=6000000; assert(timestamp.request.deadline==b.deadline);
    dos_storage_leave(&timestamp); assert(file.deadline==2001000);
    s.io.arg=&b; s.io.flush=budget_flush; s.io.write=budget_write;
    assert(dos_save_commit(&s,false)==-VFS_ETIMEOUT);
    assert(b.flushes==2 && b.now==32001000 && !s.failed && !s.readonly && s.pending && s.committed==frontier);
    dos_storage_leave(&storage); assert(file.deadline==34001000); fs_request_leave(&ambient);
    s.io=io; OK(dos_save_commit(&s,true)); dos_save_release(&s); s=(struct dos_save){0};
    OK(dos_save_open(&s,&io,&id,f->size)); OK(dos_save_read(&s,7,sector));
    dos_save_release(&s); fs_lock_destroy(&b.gate); free(f);
    puts("PASS total storage budget: 6 s gate wait + 6 s timestamp scope + both 10 s journal barriers expire at original 30 s budget; retry/replay succeeds");
}
/* fx-relbeta2 regression: the recipe's partitioned base (MBR, one FAT16
 * partition at LBA 63, BPB with 16/63 CHS and 63 hidden sectors) is what
 * UNIFIED.IMG and the H57 BASE.IMG contain. The fixture provider took the
 * capacity from a superfloppy BPB at LBA 0 and aborted on every partitioned
 * base (H57 pakread/space/notifications/progress/growing-files). Base 128 MiB
 * and Games 256 MiB, stored without their zero tails: the provider capacity
 * is the partition end, the last sector reads zeros, takes a write and reads
 * it back, and the first sector past the end is refused. */
static void partitioned_provider_test(void) {
    static uint8_t image[(63u+617u)*512u];
    for (unsigned mib=128;mib<=256;mib*=2) {
        uint32_t total=mib*2048u-63u, fats=mib==128 ? 128u : 256u, stored=63u+73u+2u*fats+32u;
        memset(image,0,sizeof(image));
        uint8_t *mbr=image, *b=image+63u*512u;
        mbr[446]=0x80; mbr[450]=0x0e; fs_wr32(mbr+454,63); fs_wr32(mbr+458,total); fs_wr16(mbr+510,0xaa55);
        b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIUPART ",8);
        fs_wr16(b+11,512); b[13]=mib==128 ? 8 : 16; fs_wr16(b+14,73); b[16]=2; fs_wr16(b+17,512);
        b[21]=0xf8; fs_wr16(b+22,(uint16_t)fats); fs_wr16(b+24,63); fs_wr16(b+26,16);
        fs_wr32(b+28,63); fs_wr32(b+32,total); b[38]=0x29; memcpy(b+54,"FAT16   ",8); fs_wr16(b+510,0xaa55);
        for (unsigned i=0;i<2;i++) { uint8_t *fat=b+(73u+i*fats)*512u; fs_wr16(fat,0xfff8); fs_wr16(fat+2,0xffff); }
        format(system_disk,SYSTEM_SECTORS);
        system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
            .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=system_disk};
        OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
        vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
        OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
        int base=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(base>=0);
        size_t done=0; OK(vfs_write(&table,base,image,stored*512u,&done)); assert(done==stored*512u);
        OK(vfs_commit(&table,base)); OK(vfs_close(&table,base));
        struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'c');
        struct blkdev *p=durability_provider_open(&space,&id); durability_provider_buffer();
        assert(p->capacity==63u+total);
        uint8_t sector[512], got[512]; memset(got,0xee,sizeof(got));
        OK(p->read(p,63,1,got)); assert(!memcmp(got,b,512));
        OK(p->read(p,p->capacity-1,1,got));
        for (unsigned i=0;i<512;i++) assert(!got[i]);
        memset(sector,0x5c,sizeof(sector)); OK(p->write(p,p->capacity-1,1,sector));
        OK(p->read(p,p->capacity-1,1,got)); assert(!memcmp(got,sector,512));
        assert(p->read(p,p->capacity,1,got) && p->write(p,p->capacity,1,sector));
        OK(durability_provider_orderly_close());
        durability_provider_close();
        p=durability_provider_open(&space,&id);
        assert(p->capacity==63u+total && durability_provider_save()->sealed);
        OK(p->read(p,p->capacity-1,1,got)); assert(!memcmp(got,sector,512));
        durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    }
    puts("fx-relbeta2 provider: PASS partitioned 128/256 MiB bases, capacity from the partition, last-sector IO and commit/reopen");
}
