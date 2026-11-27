/* Production IFS/provider/journal/outer FAT/cache, deterministic ATA cost.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned copy_commits,copy_transactions,copy_growth_barriers,copy_commit_barriers;
static bool copy_commit_timeout;
static bool copy_seal_timeout;
static int (*copy_seal_flush_real)(void *);
static int copy_seal_flush(void *arg) {
    if (copy_seal_timeout) { copy_seal_timeout=false; return -VFS_ETIMEOUT; }
    return copy_seal_flush_real(arg);
}
void durability_provider_buffer(void);
int durability_provider_ready(void *);
uint32_t durability_provider_progress(void *,uint64_t *);
void durability_provider_clock(uint64_t (*)(void *));
void durability_provider_poll(void);
static pthread_mutex_t copy_lazy_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t copy_lazy_event=PTHREAD_COND_INITIALIZER;
static bool copy_lazy_due,copy_lazy_stop;
static unsigned copy_lazy_runs,copy_capacity_waits;
static void copy_pause(void *arg) {
    (void)arg; durability_clock+=1000;
    struct timespec delay={0,1000000}; nanosleep(&delay,0);
}
static int copy_ready(void *arg) {
    if (dos_save_buffer_pressure(durability_provider_save())) {
        copy_capacity_waits++;
        pthread_mutex_lock(&copy_lazy_lock); copy_lazy_due=true;
        pthread_cond_signal(&copy_lazy_event); pthread_mutex_unlock(&copy_lazy_lock);
    }
    return durability_provider_ready(arg);
}
static void *copy_lazy(void *arg) {
    (void)arg;
    pthread_mutex_lock(&copy_lazy_lock);
    for (;;) {
        while (!copy_lazy_due && !copy_lazy_stop) pthread_cond_wait(&copy_lazy_event,&copy_lazy_lock);
        if (copy_lazy_stop) break;
        copy_lazy_due=false; pthread_mutex_unlock(&copy_lazy_lock);
        /* Use the production lazy-busy claim: a writer may already be
         * draining. Two uncoordinated volume flushes are not the supervisor. */
        durability_provider_poll(); copy_lazy_runs++;
        pthread_mutex_lock(&copy_lazy_lock);
    }
    pthread_mutex_unlock(&copy_lazy_lock); return 0;
}
static int copy_timeout_after=-1;
static int copy_fill_after=-1;
static unsigned copy_capacity_errors;
static int copy_slice_room=-1;
int __real_vfs_write(struct vfs_table *,int,const void *,size_t,size_t *);
int __wrap_vfs_write(struct vfs_table *t,int h,const void *data,size_t n,size_t *done) {
    bool filled=false;
    bool slice=copy_slice_room>=0;
    unsigned slice_pending=0;
    if (slice) {
        struct dos_save *s=durability_provider_save();
        uint8_t sector[512]={0x37}; unsigned at=16000;
        while (s->pending<3520u-(unsigned)copy_slice_room)
            OK(commit_volume->provider->write(commit_volume->provider,at++,1,sector));
        slice_pending=s->pending; copy_slice_room=-1;
    }
    if (copy_fill_after==0) {
        copy_fill_after=-1; filled=true;
        struct blkdev *p=commit_volume->provider;
        uint8_t sector[512]={0x7b}; unsigned at=8000; int e;
        while (!(e=p->write(p,at++,1,sector))) { }
        assert(e==-FS_EAGAIN && dos_save_buffer_pressure(durability_provider_save()));
    } else if (copy_fill_after>0) copy_fill_after--;
    if (copy_timeout_after==0) {
        copy_timeout_after=-1; const struct vfs_request *r=fs_request_current(); assert(r);
        durability_clock+=DOS_FILE_WRITE_BUDGET_US; *done=0; return -VFS_ETIMEOUT; /* an internal bound expired */
    }
    if (copy_timeout_after>0) copy_timeout_after--;
    int e=__real_vfs_write(t,h,data,n,done);
    if (slice) {
        assert(e==-FS_EAGAIN && !*done && durability_provider_save()->pending==slice_pending);
        copy_capacity_errors++;
    }
    if (filled) { assert(e==-FS_EAGAIN); copy_capacity_errors++; }
    return e;
}
int __real_dos_save_commit(struct dos_save *,bool);
static _Thread_local bool copy_in_commit;
int __real_dos_save_writeback(struct dos_save *);
int __wrap_dos_save_writeback(struct dos_save *s) {
    unsigned before=physical_flushes,growth=copy_growth_barriers;
    bool frozen=s->frozen!=0;
    int e=__real_dos_save_writeback(s);
    if (copy_measuring && !copy_in_commit) {
        copy_commits+=!e && frozen;
        copy_commit_barriers+=physical_flushes-before-(copy_growth_barriers-growth);
    }
    return e;
}
int __wrap_dos_save_commit(struct dos_save *s,bool seal) {
    if (copy_commit_timeout) {
        copy_commit_timeout=false; const struct vfs_request *r=fs_request_current(); assert(r);
        durability_clock+=DOS_STORAGE_BUDGET_US; return -VFS_ETIMEOUT; /* an internal bound expired */
    }
    unsigned before=physical_flushes,growth=copy_growth_barriers; uint32_t frontier=s->committed;
    bool seal_cut=seal && copy_seal_timeout;
    if (seal_cut) { copy_seal_flush_real=s->io.flush; s->io.flush=copy_seal_flush; }
    copy_in_commit=true;
    int e=__real_dos_save_commit(s,seal);
    copy_in_commit=false;
    if (seal_cut) s->io.flush=copy_seal_flush_real;
    if (copy_measuring) {
        copy_commits+=s->committed!=frontier;
        copy_commit_barriers+=physical_flushes-before-(copy_growth_barriers-growth);
    }
    return e;
}
int __real_vfs_journal_write(struct vfs_table *,int,uint32_t,const void *,size_t,size_t *);
int __wrap_vfs_journal_write(struct vfs_table *t,int h,uint32_t at,const void *data,size_t n,size_t *done) {
    unsigned before=physical_flushes;
    int e=__real_vfs_journal_write(t,h,at,data,n,done);
    if (copy_measuring) copy_growth_barriers+=physical_flushes-before;
    return e;
}
int __real_vfs_journal_append(struct vfs_table *,int,uint32_t,unsigned,void (*)(void *,uint32_t,void *,unsigned),void *);
int __wrap_vfs_journal_append(struct vfs_table *t,int h,uint32_t at,unsigned n,
                              void (*read_data)(void *,uint32_t,void *,unsigned),void *arg) {
    unsigned before=physical_flushes;
    int e=__real_vfs_journal_append(t,h,at,n,read_data,arg);
    if (copy_measuring) copy_growth_barriers+=physical_flushes-before;
    return e;
}
int __real_fat_transaction_run(struct fat_volume *,const struct fat_transaction_args *,const struct fat_transaction_guard *);
int __wrap_fat_transaction_run(struct fat_volume *v,const struct fat_transaction_args *a,const struct fat_transaction_guard *g) {
    if (copy_measuring && v==&native && a->op!=FAT_TX_LOOKUP && a->op!=FAT_TX_NEXT && a->op!=FAT_TX_COMMIT)
        copy_transactions++;
    return __real_fat_transaction_run(v,a,g);
}
static void copy_format(uint8_t *disk,unsigned sectors) {
    memset(disk,0,(size_t)sectors*512);
    unsigned fats=sectors/(256u*8u)+1;
    uint8_t *b=disk; b[0]=0xeb; b[1]=0x3c; b[2]=0x90;
    memcpy(b+3,"CIUCOPY ",8); fs_wr16(b+11,512); b[13]=8; fs_wr16(b+14,1); b[16]=2;
    fs_wr16(b+17,512); fs_wr32(b+32,sectors); b[21]=0xf8; fs_wr16(b+22,(uint16_t)fats);
    b[38]=0x29; fs_wr32(b+39,0x640065); memcpy(b+43,"COPY TEST  ",11);
    memcpy(b+54,"FAT16   ",8); b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(disk+(1+i*fats)*512,0xfff8); fs_wr16(disk+(1+i*fats)*512+2,0xffff); }
}
static void provider_capacity_tests(void) {
    for (unsigned sparse=0;sparse<=1;sparse++) {
        commit_large_inner=sparse; commit_setup(); commit_large_inner=false;
        struct blkdev *p=commit_volume->provider;
        unsigned sectors=sparse ? 131072u : DISK_SECTORS;
        assert(p->capacity==sectors && commit_volume->fat.sectors==sectors);
        struct fat_entry entry; OK(vfs_stat(&table,"C:\\BASE.IMG",&entry));
        assert(entry.size==sizeof(base_disk));
        uint8_t got[512],bytes[512]; memset(bytes,0xe7,sizeof(bytes));
        OK(p->read(p,sectors-1,1,got));
        for (unsigned i=0;i<sizeof(got);i++) assert(!got[i]);
        unsigned pending=durability_provider_save()->pending;
        assert(p->read(p,sectors,1,got)==-FS_EINVAL);
        assert(p->write(p,sectors,1,bytes)==-FS_EINVAL);
        assert(durability_provider_save()->pending==pending);
        OK(p->write(p,sectors-1,1,bytes)); OK(dos_file_volume_flush(commit_volume));
        commit_abandon(); commit_reopen(); p=commit_volume->provider;
        assert(p->capacity==sectors && commit_volume->fat.sectors==sectors);
        OK(p->read(p,sectors-1,1,got)); assert(!memcmp(got,bytes,sizeof(got)));
        commit_abandon();
    }
    puts("PASS provider geometry: full 4 MiB and sparse 64 MiB BPBs, zero tail, last-sector write/replay, boundary rejection without mutation");
}
static void buffer_capacity_tests(void) {
    /* The complete batch and repair reserve must fit inside the BPB. */
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    struct dos_save *s=durability_provider_save();
    uint8_t bytes[512]; memset(bytes,0xe7,sizeof(bytes));
    struct blkdev *provider=commit_volume->provider;
    unsigned count=0; int e=0;
    while (!(e=provider->write(provider,8000+count,1,bytes))) count++;
    assert(e==-FS_EAGAIN && count && dos_save_buffer_pressure(s) && !s->readonly && !s->failed && !s->full);
    s->failed=true; assert(durability_provider_ready(0)==-FS_EIO);
    s->full=true; assert(durability_provider_ready(0)==-FS_EIO);
    s->failed=s->full=false;
    struct vfs_request request={.deadline=durability_clock+30000000,.now=durability_wall,.pause=durability_pause};
    struct fs_request_scope scope;
    request.storage=true; request.deadline=durability_clock+30000000; fs_request_enter(&scope,&request);
    unsigned repair=0;
    while (!(e=provider->write(provider,8000+count+repair,1,bytes))) repair++;
    fs_request_leave(&scope);
    assert(e==-FS_EAGAIN && repair==64 && !s->readonly && !s->failed && !s->full);
    request.storage=false; request.deadline=durability_clock+30000000;
    fs_request_enter(&scope,&request);
    uint64_t start=durability_clock;
    unsigned deferred=lazy_defer_logs[0];
    /* With no supervisor running, the throttled writer drains the batch
     * itself. It must also admit a buffer filled through the repair reserve. */
    OK(durability_provider_ready(0));
    assert(durability_clock-start<2000000 && !s->pending && !s->buffer_pages);
    fs_request_leave(&scope);
    assert(lazy_defer_logs[0]==deferred+1);
    char path[DOS_SAVE_PATH];
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    snprintf(path,sizeof(path),"%s\\G0K2%s.COW",DOS_SAVE_ROOT,id.base);
    struct fat_entry entry; OK(vfs_stat(&table,path,&entry));
    struct dos_save_io io=s->io; dos_save_release(s);
    OK(dos_save_open(s,&io,&id,entry.size)); assert(!s->buffering && !s->append && s->rows);
    commit_abandon();
    puts("PASS journal capacity: writer drain without supervisor, retryable EAGAIN, 64 repair sectors, full batch commit and zero buffer debt");
}
static int copy_not_ready(void *arg) { (void)arg; return -FS_EAGAIN; }
static unsigned progress_mode,progress_calls;
static bool progress_cancelled(void *arg) { (void)arg; return progress_mode==4; }
static void *progress_checker(void *arg) {
    const struct vfs_request *r=arg;
    for (unsigned i=0;i<200;i++) {
        assert(!vfs_request_check(r));
        assert(fs_request_deadline(r)==UINT64_MAX);
    }
    return 0;
}
/* fx-dosvm-beta1: a DOS write has no wall-clock budget, like a native
 * write. Slow storage (6 s commits, 30 s without one, a late observation,
 * 606 s in all) delays it but never ends it; a device error or the VM's
 * stop still does. The journal capacity wait keeps its own no-progress
 * bound (dosvm_disk_write_ready): its expiry is replayed, never INT 24h. */
static int progress_ready(void *arg) {
    (void)arg;
    const struct vfs_request *r=fs_request_current();
    assert(r && fs_request_deadline(r)==UINT64_MAX && !r->deadline_at && !r->hard_deadline);
    progress_calls++;
    if (progress_mode==1) { durability_clock+=30000000; return fs_request_check(); }
    if (progress_mode==3) return -FS_EIO;
    if (progress_mode==4) return fs_request_check();
    if (progress_mode==7) { if (progress_calls>1) return 0; durability_clock+=30000000; return -VFS_ETIMEOUT; }
    for (unsigned i=0;i<(progress_mode==5 ? 101u : 8u);i++) {
        durability_clock+=6000000;
        int e=fs_request_check(); if (e) return e;
        if (progress_mode!=2) commit_pending_sector();
        OK(dos_file_volume_flush(commit_volume));
        if (progress_mode==6) {
            /* Observe the completed six-second commit only after another
             * thirty seconds asleep: still no expiry. */
            durability_clock+=30000000;
            return fs_request_check();
        }
        if (!progress_mode && !i) {
            pthread_t checks[2];
            for (unsigned j=0;j<2;j++) assert(!pthread_create(&checks[j],0,progress_checker,(void *)r));
            for (unsigned j=0;j<2;j++) assert(!pthread_join(checks[j],0));
        }
        e=fs_request_check(); if (e) return e;
        if (!progress_mode) assert(blk_request_remaining_ms()==UINT32_MAX);
        if (progress_mode==5 && i==98) {
            struct dos_storage_scope storage; dos_storage_enter(&storage,0);
            assert(!storage.request.hard_deadline && !storage.request.deadline_at && storage.request.deadline==UINT64_MAX);
            durability_clock+=6000000;
            e=fs_request_check(); assert(!e);
            dos_storage_leave(&storage);
        }
    }
    return 0;
}
static void progress_budget_tests(void) {
    static const uint64_t expected[]={48000000,30000000,48000000,0,0,612000000,36000000,30000000};
    for (progress_mode=0;progress_mode<8;progress_mode++) {
        commit_setup(); commit_ifs_start(); struct dfv2_critical c;
        struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
        OK(dos_file_volume_flush(commit_volume));
        commit_ifs.write_ready=progress_ready; commit_ifs.write_progress=durability_provider_progress;
        durability_provider_clock(durability_wall);
        commit_ifs.ops.stopped=progress_cancelled;
        uint64_t start=durability_clock; progress_calls=0;
        unsigned slow=commit_ifs.stats.slow,again=commit_ifs.stats.reattempts;
        k=commit_ifs_call(0x09,512,false,&c);
        uint64_t elapsed=durability_clock-start;
        if (elapsed<expected[progress_mode] || elapsed>expected[progress_mode]+1000000)
            fprintf(stderr,"progress mode=%u elapsed=%llu flags=%x ax=%u raise=%u calls=%u\n",progress_mode,
                (unsigned long long)elapsed,k.flags,k.ax,c.raise,progress_calls);
        assert(elapsed>=expected[progress_mode] && elapsed<=expected[progress_mode]+1000000);
        if (progress_mode==3 || progress_mode==4) {
            assert(k.flags&1);
            assert(fs_rd32(durability_guest+0x82000+0x15)==0); /* no partial SFT publication */
            if (progress_mode==3) assert(c.raise && k.ax==29);   /* a device error is still INT 24h */
            if (progress_mode==4) assert(!c.raise);              /* cancellation never is */
        } else {
            assert(!(k.flags&1) && k.cx==512 && !c.raise && fs_rd32(durability_guest+0x82000+0x15)==512);
            assert(commit_ifs.stats.slow==slow+1 && commit_ifs.stats.reattempts==again+(progress_mode==7));
            assert(progress_calls==(progress_mode==7 ? 2u : 1u));
        }
        assert(!durability_provider_save()->failed && !durability_provider_save()->readonly);
        commit_ifs.ops.stopped=0; commit_volume->table.request=0;
        commit_abandon();
    }
    puts("PASS fx-dosvm-beta1 write without budget: 48 s with 6 s commits, 30 s and 48 s without one, late observation, 612 s with a nested storage scope, capacity-wait expiry replayed once; full count, no INT24; device error INT24 and cancellation retained");
}
static void capacity_slice_retry_test(void) {
    for (unsigned prefix=0;prefix<=1;prefix++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        durability_provider_buffer(); durability_provider_bind(commit_volume);
        commit_ifs_start(); commit_ifs.write_ready=copy_ready; commit_ifs.ops.pause=copy_pause;
        struct dfv2_critical c;
        struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
        for (unsigned i=0;i<8192;i++) durability_guest[0x50800+i]=(uint8_t)(i*37u+i/512);
        pthread_t worker; copy_lazy_due=copy_lazy_stop=false; copy_lazy_runs=copy_capacity_waits=0;
        assert(!pthread_create(&worker,0,copy_lazy,0));
        unsigned errors=copy_capacity_errors,failed=commit_ifs.stats.failed;
        copy_fill_after=(int)prefix;
        k=commit_ifs_call(0x09,8192,false,&c);
        assert(!(k.flags&1) && k.cx==8192 && !c.raise && copy_capacity_errors==errors+1);
        assert(commit_ifs.stats.failed==failed && copy_capacity_waits);
        k=commit_ifs_call(0x06,0,false,&c); assert(!(k.flags&1));
        pthread_mutex_lock(&copy_lazy_lock); copy_lazy_stop=true; pthread_cond_signal(&copy_lazy_event);
        pthread_mutex_unlock(&copy_lazy_lock); assert(!pthread_join(worker,0));
        assert(!durability_provider_save()->pending);
        commit_abandon(); commit_reopen();
        int h=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(h>=0);
        uint8_t data[8192]; size_t got=0; OK(vfs_read(&commit_volume->table,h,data,sizeof(data),&got));
        assert(got==8192);
        for (unsigned i=0;i<8192;i++) assert(data[i]==(uint8_t)(i*37u+i/512));
        OK(vfs_close(&commit_volume->table,h)); commit_abandon();
    }
    puts("PASS capacity EAGAIN stays internal: full production journal before first/second slice, lazy drain without VFS ownership, full count/no DOS 21 or INT24, exact replay data");
}
static void journal_reader_fault_test(void) {
    commit_setup();
    int h=vfs_open(&table,"C:\\BASE.IMG",VFS_READ,VFS_DENY_WRITE,0); assert(h>=0);
    cache_invalidate(&cache,&system_device,true);
    system_device.quarantined=true;
    struct fat_cursor cursor={0}; uint8_t data[512]; size_t done=0;
    assert(vfs_journal_read(&table,h,&cursor,0,data,sizeof(data),&done)==-FS_EIO);
    assert(!done); /* quarantined identity refuses admission before parsing */
    system_device.quarantined=false;
    struct fat_entry before=table.handles[h]->node->entry;
    table.handles[h]->node->entry.first=native.clusters+2;
    assert(vfs_journal_read(&table,h,&cursor,0,data,sizeof(data),&done)==-FS_EUCLEAN);
    assert(!done && native.readonly && (native.ro_reasons&FAT_RO_CORRUPT));
    table.handles[h]->node->entry=before;
    OK(vfs_close(&table,h)); commit_abandon();
    puts("PASS journal prefix read fault: quarantined identity refused; private-parser chain corruption revokes the owning volume gate");
}
static void ifs_failure_log_tests(void) {
    commit_setup(); commit_ifs_start(); struct dfv2_critical c;
    struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    commit_ifs.write_ready=copy_not_ready;
    unsigned before=ifs_failure_logs;
    for (unsigned i=0;i<32;i++) {
        k=commit_ifs_call(0x09,512,false,&c); assert(k.flags&1);
    }
    assert(commit_ifs.stats.failed==32 && ifs_failure_logs-before==DFV2_IFS_FAILURES);
    assert(strstr(ifs_failure_log,"fn=1109 err=-11 name=SLOW.DAT dos=") &&
           strstr(ifs_failure_log,"vm=1 generation=1"));
    assert(!strcmp(commit_ifs.failure[0].name,"SLOW.DAT"));
    /* The table stays bounded, but a later failure is still logged. */
    durability_clock+=1000000;
    durability_guest[0x82000+0x20]='\n';
    k=commit_ifs_call(0x09,512,false,&c); assert(k.flags&1);
    assert(ifs_failure_logs-before==DFV2_IFS_FAILURES+1);
    assert(strstr(ifs_failure_log,"name=?LOW.DAT ") && !strchr(ifs_failure_log,'\n'));
    commit_ifs.write_ready=0;
    k=commit_ifs_call(0x06,0,false,&c); assert(!(k.flags&1));
    commit_abandon();
    puts("PASS IFS failure log: function/error/leaf, eight-record burst then one/second, continued sampling and escaped controls");
}
static struct dfv2_call copy_timed_call(unsigned sub,unsigned count,struct dfv2_critical *critical,uint64_t *longest) {
    uint64_t start=durability_clock,bytes=physical_bytes+copy_read_bytes;
    struct dfv2_call k=commit_ifs_call(sub,count,false,critical);
    /* Charge all transport/transfer work that ran during this request,
     * including the lazy worker. This conservatively includes overlap. */
    uint64_t elapsed=durability_clock-start+(physical_bytes+copy_read_bytes-bytes)*1000000/33000000;
    if (elapsed>*longest) *longest=elapsed;
    return k;
}
static void copy_perf_tests(void) {
    progress_budget_tests();
    provider_capacity_tests();
    buffer_capacity_tests();
    capacity_slice_retry_test();
    journal_reader_fault_test();
    ifs_failure_log_tests();
    const unsigned outer_sectors=131072,inner_sectors=65536;
    uint8_t *outer=calloc(outer_sectors,512),*inner=calloc(inner_sectors,512); assert(outer && inner);
    const struct { unsigned mib,chunk,files; } cases[]={
        {1,16384,1},{4,16384,1},{12,16384,1},
        {12,512,3},{12,1024,3},{12,2048,3},{12,4096,3}
    };
    for (unsigned run=0;run<sizeof(cases)/sizeof(*cases);run++) {
        unsigned mib=cases[run].mib,chunk=cases[run].chunk,files=cases[run].files;
        unsigned file_bytes=mib*1024u*1024/files;
        copy_format(outer,outer_sectors); copy_format(inner,inner_sectors);
        physical_stopped=false; physical_cut_at=0;
        system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
            .capacity=outer_sectors,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=outer};
        OK(cache_init(&cache,8u*1024*1024)); OK(fat_mount(&native,&cache,&system_device,0,outer_sectors,true));
        vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
        OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
        int base=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(base>=0);
        size_t done=0; OK(vfs_write(&table,base,inner,(size_t)inner_sectors*512,&done)); assert(done==(size_t)inner_sectors*512);
        OK(vfs_commit(&table,base)); OK(vfs_close(&table,base));
        struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
        struct blkdev *provider=durability_provider_open(&space,&id);
        durability_provider_buffer();
        commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
        OK(dos_file_volume_open(commit_volume,&cache,provider,true)); durability_provider_bind(commit_volume); commit_ifs_start();
        commit_ifs.write_ready=copy_ready; commit_ifs.ops.pause=copy_pause;
        pthread_t worker; copy_lazy_due=copy_lazy_stop=false; copy_lazy_runs=copy_capacity_waits=0;
        assert(!pthread_create(&worker,0,copy_lazy,0));
        unsigned before=physical_flushes; uint64_t bytes=physical_bytes,start=durability_clock;
        copy_commands=copy_read_bytes=0; copy_commits=copy_transactions=copy_growth_barriers=copy_commit_barriers=0;
        copy_measuring=true;
        struct dfv2_critical critical;
        uint64_t longest=0;
        struct dfv2_call k;
        for (unsigned file=0;file<files;file++) {
            /* Keep one provider/journal/lazy worker across sequential files,
             * as an extractor does. Only the closed guest SFT is reused. */
            if (file) {
                commit_ifs_start(); commit_ifs.write_ready=copy_ready; commit_ifs.ops.pause=copy_pause;
            }
            if (files>1) snprintf((char *)durability_guest+0x80000+DFV2_SDA_FN1,128,"C:\\SLOW%u.DAT",file);
            k=copy_timed_call(0x17,0,&critical,&longest); assert(!(k.flags&1) && !critical.raise);
            for (unsigned at=0;at<file_bytes;at+=chunk) {
                for (unsigned i=0;i<chunk;i++) durability_guest[0x50800+i]=(uint8_t)((at+i)*131u+(at+i)/4096+file*71u);
                k=copy_timed_call(0x09,chunk,&critical,&longest);
                assert(!(k.flags&1) && k.cx==chunk && !critical.raise);
            }
            if (mib==1) assert(physical_flushes==before && !copy_commits); /* zero barriers in INT 21h writes */
            k=copy_timed_call(0x06,0,&critical,&longest); assert(!(k.flags&1) && !critical.raise);
        }
        pthread_mutex_lock(&copy_lazy_lock); copy_lazy_stop=true; pthread_cond_signal(&copy_lazy_event);
        pthread_mutex_unlock(&copy_lazy_lock); assert(!pthread_join(worker,0));
        assert(mib==1 || (copy_lazy_runs>0 && copy_capacity_waits>0));
        copy_measuring=false;
        uint64_t written=physical_bytes-bytes,transfer=(written+copy_read_bytes)*1000000/33000000;
        printf("MEASURE COPY MiB=%u barriers=%u commits=%u outer_transactions=%u physical_bytes=%llu ATA_commands=%llu model_us=%llu growth_barriers=%u protocol_barriers=%u cache_barriers=%u\n",
            mib,physical_flushes-before,copy_commits,copy_transactions,(unsigned long long)written,
            (unsigned long long)copy_commands,(unsigned long long)(durability_clock-start+transfer),copy_growth_barriers,
            copy_commit_barriers,physical_flushes-before-copy_growth_barriers-copy_commit_barriers);
        if (mib==1) assert(physical_flushes-before<=8 && copy_commits==1);
        else if (mib==4) assert(physical_flushes-before<=18 && copy_commits<=3 && copy_transactions<=6);
        else assert(physical_flushes-before<=54 && copy_commits<=9 && copy_transactions<=18);
        printf("MEASURE COPY MiB=%u chunk=%u files=%u longest_INT21_us=%llu lazy_runs=%u capacity_waits=%u\n",
            mib,chunk,files,(unsigned long long)longest,copy_lazy_runs,copy_capacity_waits);
        assert(longest<=2000000);
        assert(written<=(uint64_t)mib*1024u*1024*202/100); /* accepted wire-format overhead, amendment 1 */
        assert(durability_clock-start+transfer<=(uint64_t)mib*1000000);
        assert(!durability_provider_save()->failed && !native.readonly && !commit_volume->fat.readonly);
        for (unsigned file=0;file<files;file++) {
            char path[32]="C:\\SLOW.DAT";
            if (files>1) snprintf(path,sizeof(path),"C:\\SLOW%u.DAT",file);
            int copied=vfs_open(&commit_volume->table,path,VFS_READ,VFS_DENY_NONE,0); assert(copied>=0);
            for (unsigned at=0;at<file_bytes;at+=4096) {
                uint8_t got[4096]; size_t done=0; OK(vfs_read(&commit_volume->table,copied,got,sizeof(got),&done));
                assert(done==sizeof(got));
                for (unsigned i=0;i<sizeof(got);i++) assert(got[i]==(uint8_t)((at+i)*131u+(at+i)/4096+file*71u));
            }
            uint8_t byte; size_t eof=1; OK(vfs_read(&commit_volume->table,copied,&byte,1,&eof)); assert(!eof);
            OK(vfs_close(&commit_volume->table,copied));
        }
        if (mib==1) {
            /* A wait expiry after one successful 4 KiB slice cannot
             * masquerade as a disk-full partial write. fx-dosvm-beta1: nor
             * as INT 24h; the request replays the original SFT range once
             * and returns the entire original count. */
            commit_ifs_start(); commit_ifs.write_ready=0;
            strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\RETRY.DAT");
            k=commit_ifs_call(0x17,0,false,&critical); assert(!(k.flags&1));
            copy_timeout_after=1;
            k=commit_ifs_call(0x09,16384,false,&critical);
            assert(!(k.flags&1) && !critical.raise && k.cx==16384 && fs_rd32(durability_guest+0x82000+0x15)==16384);
            assert(commit_ifs.file[0].dirty && !commit_ifs.retry.armed && commit_ifs.stats.reattempts==1 && !commit_ifs.stats.critical);
            k=commit_ifs_call(0x06,0,false,&critical); assert(!(k.flags&1));
            struct fat_entry replayed; OK(vfs_stat(&commit_volume->table,"C:\\RETRY.DAT",&replayed)); assert(replayed.size==16384);
            puts("PASS IFS partial wait expiry: original count/position retained, replayed without INT24, full range written once");
            commit_ifs_start();
            strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\SYNC.DAT");
            k=commit_ifs_call(0x17,0,false,&critical); assert(!(k.flags&1));
            fs_wr16(durability_guest+0x82000+2,0x4002);
            copy_commit_timeout=true;
            k=commit_ifs_call(0x09,512,false,&critical);
            assert(!(k.flags&1) && !critical.raise && k.cx==512 && fs_rd32(durability_guest+0x82000+0x15)==512);
            assert(commit_ifs.stats.reattempts==1 && !commit_ifs.stats.critical);
            k=commit_ifs_call(0x06,0,false,&critical); assert(!(k.flags&1));
            struct fat_entry sync; OK(vfs_stat(&commit_volume->table,"C:\\SYNC.DAT",&sync)); assert(sync.size==512);
            puts("PASS IFS O_SYNC commit expiry: replayed without INT24, overwrites the original range and never appends it twice");
        }
        commit_abandon();
    }
    free(inner); free(outer);
}
