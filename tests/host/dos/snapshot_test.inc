/* Idle snapshot overlap, immutable-prefix reads and crash/retry ownership.
 * SPDX-License-Identifier: GPL-2.0-only */
static pthread_mutex_t snapshot_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t snapshot_event=PTHREAD_COND_INITIALIZER;
static unsigned snapshot_events,snapshot_block,snapshot_cut;
static bool snapshot_paused,snapshot_resume,snapshot_inject,snapshot_torn;
static int snapshot_error,snapshot_result;
static uint8_t snapshot_old[512],snapshot_new[512],snapshot_later[512];
static bool snapshot_cached;
void durability_provider_read_cache(void);
static int snapshot_probe(struct blkdev *d,uint64_t lba,const void *bytes,bool barrier) {
    unsigned at=++snapshot_events;
    if (snapshot_inject) {
        snapshot_inject=false;
        struct blkdev *p=commit_volume->provider;
        OK(p->write(p,7001,1,snapshot_later));
        OK(p->write(p,7002,1,snapshot_later));
        OK(p->write(p,7003,1,snapshot_later));
    }
    if (at==snapshot_cut) {
        if (!barrier && snapshot_torn) memcpy((uint8_t *)d->ctx+lba*512u,bytes,173);
        if (snapshot_error==-FS_EIO) physical_stopped=true;
        return snapshot_error;
    }
    pthread_mutex_lock(&snapshot_lock);
    if (at==snapshot_block) {
        snapshot_paused=true; pthread_cond_broadcast(&snapshot_event);
        struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=10;
        while (!snapshot_resume) assert(!pthread_cond_timedwait(&snapshot_event,&snapshot_lock,&until));
    }
    pthread_mutex_unlock(&snapshot_lock); return 0;
}
static void snapshot_setup(void) {
    commit_setup();
    if (snapshot_cached) durability_provider_read_cache();
    memset(snapshot_old,0x11,512); memset(snapshot_new,0x22,512); memset(snapshot_later,0x33,512);
    struct blkdev *p=commit_volume->provider;
    for (unsigned i=0;i<3;i++) OK(p->write(p,7000+i,1,snapshot_old));
    OK(dos_file_volume_flush(commit_volume));
    OK(p->write(p,7001,1,snapshot_new)); OK(p->write(p,7002,1,snapshot_new));
    snapshot_events=snapshot_block=snapshot_cut=0;
    snapshot_paused=snapshot_resume=snapshot_inject=snapshot_torn=false;
    snapshot_error=-FS_EIO; snapshot_io=snapshot_probe;
}
static void *snapshot_flush(void *arg) {
    snapshot_result=dos_file_volume_flush(arg); return 0;
}
static unsigned snapshot_overlap(unsigned block) {
    snapshot_setup(); snapshot_block=block;
    commit_ifs_start();
    pthread_t worker; assert(!pthread_create(&worker,0,snapshot_flush,commit_volume));
    pthread_mutex_lock(&snapshot_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=10;
    while (!snapshot_paused) assert(!pthread_cond_timedwait(&snapshot_event,&snapshot_lock,&until));
    pthread_mutex_unlock(&snapshot_lock);
    struct dos_save *s=durability_provider_save(); assert(s->writing && s->frozen);
    uint8_t got[512]; struct blkdev *p=commit_volume->provider;
    OK(p->read(p,7000,1,got)); assert(!memcmp(got,snapshot_old,512)); /* committed prefix, append description busy */
    OK(p->write(p,7001,1,snapshot_later));
    OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_later,512));
    OK(p->read(p,7002,1,got)); assert(!memcmp(got,snapshot_new,512));
    /* This IFS publication reads the previously committed FAT and directory
     * and writes into the next batch. The transport remains stopped. */
    struct dfv2_critical c;
    struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    k=commit_ifs_call(0x09,512,false,&c); assert(!(k.flags&1) && k.cx==512 && !c.raise);
    assert(s->writing && s->buffer && s->pending>2 && s->buffer_pages<=458);
    /* A second lazy capture must not take ownership of this frozen batch. */
    assert(dos_file_volume_flush(commit_volume)==-FS_EAGAIN);
    pthread_mutex_lock(&snapshot_lock); snapshot_resume=true;
    pthread_cond_broadcast(&snapshot_event); pthread_mutex_unlock(&snapshot_lock);
    assert(!pthread_join(worker,0)); OK(snapshot_result);
    unsigned events=snapshot_events; snapshot_io=0;
    assert(!s->writing && !s->frozen && s->buffer && s->pending);
    OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_later,512));
    OK(p->read(p,7002,1,got)); assert(!memcmp(got,snapshot_new,512));
    /* Explicit close commits both the newer FAT publication and overwrite. */
    k=commit_ifs_call(0x06,0,false,&c); assert(!(k.flags&1));
    assert(!s->pending && !s->buffer_pages);
    commit_abandon(); commit_reopen();
    p=commit_volume->provider; OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_later,512));
    int fd=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(fd>=0);
    size_t done=0; OK(vfs_read(&commit_volume->table,fd,got,512,&done)); assert(done==512 && got[0]==0x5a);
    OK(vfs_close(&commit_volume->table,fd)); commit_abandon(); return events;
}
static void snapshot_mirror_test(void) {
    snapshot_setup();
    int fd=vfs_open(&commit_volume->table,"C:\\CUT.DAT",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
    snapshot_block=1;
    pthread_t worker; assert(!pthread_create(&worker,0,snapshot_flush,commit_volume));
    pthread_mutex_lock(&snapshot_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=10;
    while (!snapshot_paused) assert(!pthread_cond_timedwait(&snapshot_event,&snapshot_lock,&until));
    pthread_mutex_unlock(&snapshot_lock);
    struct blkdev *p=commit_volume->provider;
    mirror_write_next=p->write; p->write=mirror_write;
    struct vfs_request request={.deadline=durability_clock+DOS_FILE_WRITE_BUDGET_US,
        .now=durability_wall,.pause=durability_pause,.cancelled=mirror_cancel};
    commit_volume->table.request=&request; mirror_cancelled=false; mirror_interrupt=2;
    size_t done=0; struct fs_request_scope scope; fs_request_enter(&scope,&request);
    assert(vfs_write(&commit_volume->table,fd,snapshot_later,512,&done)==-VFS_ECANCELLED);
    fs_request_leave(&scope); commit_volume->table.request=0; mirror_cancelled=false;
    assert(commit_volume->fat.mirror_pending);
    pthread_mutex_lock(&snapshot_lock); snapshot_resume=true;
    pthread_cond_broadcast(&snapshot_event); pthread_mutex_unlock(&snapshot_lock);
    assert(!pthread_join(worker,0)); OK(snapshot_result); snapshot_io=0;
    /* The old snapshot became durable while the newer mirror intent was
     * incomplete. Power loss must discard that intent, not commit half. */
    assert(durability_provider_save()->pending && commit_volume->fat.mirror_pending);
    commit_abandon(); commit_reopen();
    assert(!commit_volume->fat.mirror_pending && !commit_volume->fat.readonly);
    write_file(&commit_volume->table,"C:\\AFTER.DAT","writable after overlap");
    commit_abandon();
    puts("PASS overlap mirror: old complete publication commits during newer interrupted FAT mirror; power-cut replay stays writable");
}
static int (*ordered_append)(struct dos_save *,uint32_t,unsigned,void (*)(void *,uint32_t,void *,unsigned),void *);
static void scrambled_copy(void *arg,uint32_t at,void *out,unsigned n) { memcpy(out,(uint8_t *)arg+at,n); }
static int scrambled_append(struct dos_save *s,uint32_t at,unsigned n,
                            void (*read_data)(void *,uint32_t,void *,unsigned),void *arg) {
    uint8_t bytes[512];
    /* The digest must not depend on callback order, partial header reads,
     * repeat reads or a reader that stops part way through the batch. */
    read_data(arg,2048,bytes,512);
    read_data(arg,1024+123,bytes,17);
    read_data(arg,123,bytes,17);
    read_data(arg,123,bytes,17);
    uint8_t *encoded=malloc(n); assert(encoded);
    for (unsigned end=n;end;end-=512) read_data(arg,end-512,encoded+end-512,512);
    int e=ordered_append(s,at,n,scrambled_copy,encoded);
    free(encoded); return e;
}
static void snapshot_reader_order_test(void) {
    commit_setup(); struct dos_save *s=durability_provider_save();
    uint32_t progress=s->progress,drained=s->committed_sectors;
    unsigned sectors=s->pending+3; /* mount may already own a FAT dirty-bit publication */
    ordered_append=s->append; s->append=scrambled_append;
    struct blkdev *p=commit_volume->provider; uint8_t bytes[512];
    for (unsigned i=0;i<3;i++) { memset(bytes,0x51+i,512); OK(p->write(p,7000+i,1,bytes)); }
    OK(dos_file_volume_flush(commit_volume));
    assert(s->progress==progress+1 && s->committed_sectors==drained+sectors && !s->pending);
    commit_abandon(); commit_reopen(); p=commit_volume->provider;
    for (unsigned i=0;i<3;i++) {
        OK(p->read(p,7000+i,1,bytes));
        for (unsigned j=0;j<512;j++) assert(bytes[j]==0x51+i);
    }
    commit_abandon();
    puts("PASS incremental journal digest: out-of-order, partial and repeated callback reads replay identical committed sectors");
}
static void snapshot_cached_capacity_test(void) {
    snapshot_cached=commit_large_inner=true; snapshot_setup(); commit_large_inner=false;
    struct dos_save *s=durability_provider_save();
    struct blkdev *p=commit_volume->provider;
    uint8_t got[512];
    OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_new,512));
    unsigned row=8000; int e;
    while (!(e=p->write(p,row++,1,snapshot_old))) { }
    assert(e==-FS_EAGAIN && s->pending==3520);
    snapshot_block=1;
    pthread_t worker; assert(!pthread_create(&worker,0,snapshot_flush,commit_volume));
    pthread_mutex_lock(&snapshot_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=10;
    while (!snapshot_paused) assert(!pthread_cond_timedwait(&snapshot_event,&snapshot_lock,&until));
    pthread_mutex_unlock(&snapshot_lock);
    assert(s->writing && dos_save_frozen_sectors(s)==3520);
    /* Repair capacity permits a newer version of the cached frozen sector.
     * The following ordinary write must still reject shared capacity. Its
     * error invalidates that same 64 KiB block; the refill must merge the
     * committed prefix, frozen data and newer active version correctly. */
    struct vfs_request request={.storage=true,.deadline=UINT64_MAX,
        .now=durability_wall,.pause=durability_pause};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    OK(p->write(p,7001,1,snapshot_later));
    fs_request_leave(&scope);
    assert(p->write(p,7002,1,snapshot_later)==-FS_EAGAIN);
    OK(p->read(p,7000,1,got)); assert(!memcmp(got,snapshot_old,512));
    OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_later,512));
    OK(p->read(p,7002,1,got)); assert(!memcmp(got,snapshot_new,512));
    assert(s->pending==3521 && s->buffer_pages<=458);
    pthread_mutex_lock(&snapshot_lock); snapshot_resume=true;
    pthread_cond_broadcast(&snapshot_event); pthread_mutex_unlock(&snapshot_lock);
    assert(!pthread_join(worker,0)); OK(snapshot_result); snapshot_io=0;
    assert(!s->frozen && s->pending==1);
    /* Retry the rejected sector only after the frozen batch retires. */
    OK(p->write(p,7002,1,snapshot_later));
    OK(p->read(p,7001,1,got)); assert(!memcmp(got,snapshot_later,512));
    OK(dos_file_volume_flush(commit_volume));
    assert(!s->pending && !s->buffer_pages);
    commit_abandon(); commit_reopen(); p=commit_volume->provider;
    for (unsigned lba=7001;lba<=7002;lba++) {
        OK(p->read(p,lba,1,got)); assert(!memcmp(got,snapshot_later,512));
    }
    for (unsigned lba=8000;lba<row-1;lba++) {
        OK(p->read(p,lba,1,got)); assert(!memcmp(got,snapshot_old,512));
    }
    commit_abandon(); snapshot_cached=false;
    puts("PASS cached capacity overlap: 3520 frozen + 1 repair sector, ordinary EAGAIN, cache invalidation/refill, retirement/retry and replay verified");
}
/* fx-copyrace3: the lead's hypothesis. A batch's commit marker carries the
 * committed frontier and hash captured when it froze (dos_save_writeback's
 * previous/prefix). If a synchronous commit, a second capture or a capacity
 * drain could advance them before that batch retires, replay would stop at
 * the next marker. Fill the shared capacity, stop the full batch's writeback
 * at its first physical write, try all three plus a rejected write from the
 * foreground, then retire, retry, commit, cut power and require the replay
 * to validate the whole committed journal. */
static void snapshot_commit_during_writeback_test(void) {
    commit_large_inner=true; snapshot_setup(); commit_large_inner=false; snapshot_io=0;
    struct dos_save *s=durability_provider_save();
    struct blkdev *p=commit_volume->provider;
    unsigned row=8000; int e;
    while (!(e=p->write(p,row++,1,snapshot_old))) { }            /* capacity rejection */
    assert(e==-FS_EAGAIN && s->pending==3520);
    snapshot_io=snapshot_probe; snapshot_events=0; snapshot_block=1;
    pthread_t worker; assert(!pthread_create(&worker,0,snapshot_flush,commit_volume));
    pthread_mutex_lock(&snapshot_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=10;
    while (!snapshot_paused) assert(!pthread_cond_timedwait(&snapshot_event,&snapshot_lock,&until));
    pthread_mutex_unlock(&snapshot_lock);
    assert(s->writing && dos_save_frozen_sectors(s)==3520);
    uint32_t committed=s->committed,end=s->end; struct sha256_ctx hash=s->hash;
    assert(dos_save_commit(s,false)==-FS_EAGAIN);                 /* synchronous commit */
    assert(dos_save_freeze(s,false)==-FS_EAGAIN);                 /* second capture */
    assert(dos_file_volume_flush(commit_volume)==-FS_EAGAIN);     /* lazy drain */
    assert(p->write(p,7003,1,snapshot_later)==-FS_EAGAIN);        /* shared capacity */
    assert(s->committed==committed && s->end==end && !memcmp(&s->hash,&hash,sizeof(hash)));
    pthread_mutex_lock(&snapshot_lock); snapshot_resume=true;
    pthread_cond_broadcast(&snapshot_event); pthread_mutex_unlock(&snapshot_lock);
    assert(!pthread_join(worker,0)); OK(snapshot_result); snapshot_io=0;
    assert(!s->frozen && s->committed>committed && !s->pending);
    OK(p->write(p,7003,1,snapshot_later));                       /* retry after retirement */
    OK(p->write(p,row-1,1,snapshot_old));
    OK(dos_file_volume_flush(commit_volume)); assert(!s->pending);
    commit_abandon(); commit_reopen();                           /* asserts a whole replay */
    uint8_t got[512]; p=commit_volume->provider;
    OK(p->read(p,7003,1,got)); assert(!memcmp(got,snapshot_later,512));
    for (unsigned lba=8000;lba<row;lba++) { OK(p->read(p,lba,1,got)); assert(!memcmp(got,snapshot_old,512)); }
    commit_abandon();
    puts("PASS commit during writeback: synchronous commit, second capture, lazy drain and a capacity-rejected write leave the frozen batch's frontier and hash; every committed byte replays");
}
static void snapshot_tests(void) {
    snapshot_reader_order_test();
    unsigned events=snapshot_overlap(1);
    for (unsigned at=2;at<=events;at++) assert(snapshot_overlap(at)==events);
    printf("PASS idle overlap: IFS write and committed-prefix read finish at all %u stopped physical writes/barriers; close persists next batch\n",events);
    /* Retry and crash at every write/barrier with both batches alive. The
     * new overwrite and new row must never leak into the old frozen hash. */
    for (unsigned cut=1;cut<=events;cut++) for (unsigned torn=0;torn<2;torn++) {
        snapshot_setup(); snapshot_cut=cut; snapshot_torn=torn; snapshot_inject=true;
        assert(dos_file_volume_flush(commit_volume)==-FS_EIO); snapshot_io=0;
        struct dos_save *s=durability_provider_save(); assert(s->frozen && s->buffer && s->failed);
        commit_abandon(); physical_stopped=false; commit_reopen();
        struct blkdev *p=commit_volume->provider; uint8_t a[512],b[512],c[512];
        OK(p->read(p,7001,1,a)); OK(p->read(p,7002,1,b)); assert(!memcmp(a,b,512));
        assert(!memcmp(a,snapshot_old,512) || !memcmp(a,snapshot_new,512));
        OK(p->read(p,7003,1,c)); uint8_t zero[512]={0}; assert(!memcmp(c,zero,512));
        commit_abandon();
    }
    const int errors[]={-VFS_ETIMEOUT,-VFS_ECANCELLED,-FS_EAGAIN,-FS_ENOSPC};
    for (unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) for (unsigned cut=1;cut<=events;cut++) {
        snapshot_setup(); snapshot_cut=cut; snapshot_error=errors[i]; snapshot_inject=true;
        struct dos_save *s=durability_provider_save(); uint32_t frontier=s->committed;
        assert(dos_file_volume_flush(commit_volume)==errors[i]); snapshot_io=0;
        assert(!s->failed && !s->writing && s->frozen && s->buffer && s->committed==frontier);
        assert(!s->readonly && s->full==(errors[i]==-FS_ENOSPC));
        OK(dos_file_volume_flush(commit_volume)); /* exact old attempt, newer batch remains */
        assert(s->pending==3 && s->buffer && !s->frozen && !s->full);
        OK(dos_file_volume_flush(commit_volume)); assert(!s->pending && !s->buffer_pages);
        commit_abandon(); commit_reopen();
        uint8_t got[512]; struct blkdev *p=commit_volume->provider;
        for (unsigned row=7001;row<=7003;row++) { OK(p->read(p,row,1,got)); assert(!memcmp(got,snapshot_later,512)); }
        commit_abandon();
    }
    printf("PASS overlap recovery: %u lost/torn cuts and %u timeout/cancel/EAGAIN/ENOSPC retries; old/new snapshots atomic, newer rows and hashes isolated\n",events*2,(unsigned)(events*sizeof(errors)/sizeof(*errors)));
    snapshot_mirror_test();
    /* Quota includes both markers and unmount flags; capacity is shared. */
    snapshot_setup(); struct dos_save *s=durability_provider_save();
    snapshot_io=0; OK(dos_save_freeze(s,false)); uint32_t marker_end=s->end;
    s->quota=marker_end+2048u+s->close_sectors*1024u;
    OK(dos_save_write(s,7001,snapshot_later));
    assert(dos_save_write(s,7004,snapshot_later)==-FS_ENOSPC);
    OK(dos_save_retire(s,dos_save_writeback(s)));
    OK(dos_save_commit(s,true)); assert(s->sealed && s->end<=s->quota && !s->buffer_pages);
    commit_abandon();
    snapshot_setup(); s=durability_provider_save(); snapshot_io=0; OK(dos_save_freeze(s,false));
    unsigned count=0; int e;
    while (!(e=dos_save_write(s,8000+count,snapshot_later))) count++;
    assert(e==-FS_EAGAIN && s->pending==3520 && count==3518 && s->buffer_pages<=458);
    OK(dos_save_retire(s,dos_save_writeback(s))); OK(dos_save_commit(s,true));
    assert(!s->pending && !s->buffer_pages); commit_abandon();
    puts("PASS overlap bounds: shared 3520 ordinary/3584 repair sectors, <=458 buffer pages, reserved markers/seal fit quota, zero page debt");
    extern unsigned fs_host_page_fail;
    for (unsigned fail=1;fail<=4;fail++) {
        unsigned live=fs_host_memory_live();
        snapshot_setup(); s=durability_provider_save(); snapshot_io=0; OK(dos_save_freeze(s,false));
        fs_host_page_fail=fail;
        assert(dos_save_write(s,8000,snapshot_later)==-FS_ENOMEM);
        fs_host_page_fail=0;
        uint8_t got[512]; OK(dos_save_read(s,7001,got)); assert(!memcmp(got,snapshot_new,512));
        assert(dos_save_read(s,8000,got)==-FS_ENOENT && s->pending==2);
        OK(dos_save_write(s,8000,snapshot_later));
        OK(dos_save_retire(s,dos_save_writeback(s))); OK(dos_save_commit(s,true));
        assert(!s->buffer_pages && !s->pending); commit_abandon();
        assert(fs_host_memory_live()==live);
    }
    puts("PASS overlap allocation failures: index/head/data/LBA admission retries retain frozen data, exact row accounting and zero owned-page debt");
    /* fx-copyrace: repeat each stopped physical write/barrier with the
     * production resident VM cache. The foreground reads a committed row,
     * overwrites a frozen row into the active batch and reads both versions
     * before the old batch retires; close drains the newer batch and a fresh
     * mount verifies replay. No sleep decides the interleaving. */
    snapshot_cached=true;
    events=snapshot_overlap(1);
    for (unsigned at=2;at<=events;at++) assert(snapshot_overlap(at)==events);
    snapshot_cached=false;
    printf("PASS cached idle overlap: committed/frozen/active reads and overwrite at all %u stopped physical writes/barriers; newer batch replays\n",events);
    snapshot_cached_capacity_test();
    snapshot_commit_during_writeback_test();
}
