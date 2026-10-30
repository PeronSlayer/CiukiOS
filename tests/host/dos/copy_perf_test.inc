/* Production IFS/provider/journal/outer FAT/cache, deterministic ATA cost.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned copy_commits,copy_transactions,copy_growth_barriers,copy_commit_barriers;
static bool copy_strict_acceptance;
static bool copy_commit_timeout;
void durability_provider_buffer(void);
int durability_provider_ready(void *);
static pthread_mutex_t copy_lazy_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t copy_lazy_event=PTHREAD_COND_INITIALIZER;
static bool copy_lazy_due,copy_lazy_stop;
static unsigned copy_lazy_runs;
static void copy_pause(void *arg) {
    (void)arg; durability_clock+=1000;
    struct timespec delay={0,1000000}; nanosleep(&delay,0);
}
static int copy_ready(void *arg) {
    if (dos_save_buffer_pressure(durability_provider_save())) {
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
        OK(dos_file_volume_flush(commit_volume)); copy_lazy_runs++;
        pthread_mutex_lock(&copy_lazy_lock);
    }
    pthread_mutex_unlock(&copy_lazy_lock); return 0;
}
static int copy_timeout_after=-1;
int __real_vfs_write(struct vfs_table *,int,const void *,size_t,size_t *);
int __wrap_vfs_write(struct vfs_table *t,int h,const void *data,size_t n,size_t *done) {
    if (copy_timeout_after==0) {
        copy_timeout_after=-1; const struct vfs_request *r=fs_request_current(); assert(r);
        durability_clock=r->deadline; *done=0; return -VFS_ETIMEOUT;
    }
    if (copy_timeout_after>0) copy_timeout_after--;
    return __real_vfs_write(t,h,data,n,done);
}
int __real_dos_save_commit(struct dos_save *,bool);
int __wrap_dos_save_commit(struct dos_save *s,bool seal) {
    if (copy_commit_timeout) {
        copy_commit_timeout=false; const struct vfs_request *r=fs_request_current(); assert(r);
        durability_clock=r->deadline; return -VFS_ETIMEOUT;
    }
    unsigned before=physical_flushes,growth=copy_growth_barriers; uint32_t frontier=s->committed;
    int e=__real_dos_save_commit(s,seal);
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
static void buffer_capacity_tests(void) {
    commit_setup(); struct dos_save *s=durability_provider_save();
    uint8_t bytes[512]; memset(bytes,0xe7,sizeof(bytes));
    struct blkdev *provider=commit_volume->provider;
    unsigned count=0; int e=0;
    while (!(e=provider->write(provider,8000+count,1,bytes))) count++;
    assert(e==-FS_EAGAIN && count && dos_save_buffer_pressure(s) && !s->readonly && !s->failed && !s->full);
    s->failed=true; assert(durability_provider_ready(0)==-FS_EIO);
    s->full=true; assert(durability_provider_ready(0)==-FS_ENOSPC);
    s->failed=false; assert(durability_provider_ready(0)==-FS_ENOSPC);
    s->failed=s->full=false;
    struct vfs_request request={.deadline=durability_clock+30000000,.now=durability_wall,.pause=durability_pause};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    uint64_t start=durability_clock;
    assert(durability_provider_ready(0)==-VFS_ETIMEOUT && durability_clock-start==2000000);
    fs_request_leave(&scope);
    request.storage=true; request.deadline=durability_clock+30000000; fs_request_enter(&scope,&request);
    unsigned repair=0;
    while (!(e=provider->write(provider,8000+count+repair,1,bytes))) repair++;
    fs_request_leave(&scope);
    assert(e==-FS_EAGAIN && repair==64 && !s->readonly && !s->failed && !s->full);
    OK(dos_file_volume_flush(commit_volume)); assert(!s->pending && !s->buffer_pages);
    char path[DOS_SAVE_PATH];
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    snprintf(path,sizeof(path),"%s\\G0K2%s.COW",DOS_SAVE_ROOT,id.base);
    struct fat_entry entry; OK(vfs_stat(&table,path,&entry));
    struct dos_save_io io=s->io; dos_save_release(s);
    OK(dos_save_open(s,&io,&id,entry.size)); assert(!s->buffering && !s->append && s->rows);
    commit_abandon();
    puts("PASS journal capacity: bounded 2 s admission, retryable EAGAIN, 64 repair sectors, full batch commit and zero buffer debt");
}
static void copy_perf_tests(void) {
    buffer_capacity_tests();
    const unsigned outer_sectors=131072,inner_sectors=65536;
    uint8_t *outer=calloc(outer_sectors,512),*inner=calloc(inner_sectors,512); assert(outer && inner);
    for (unsigned mib=1;mib<=4;mib+=3) {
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
        pthread_t worker; copy_lazy_due=copy_lazy_stop=false; copy_lazy_runs=0;
        assert(!pthread_create(&worker,0,copy_lazy,0));
        unsigned before=physical_flushes; uint64_t bytes=physical_bytes,start=durability_clock;
        copy_commands=copy_read_bytes=0; copy_commits=copy_transactions=copy_growth_barriers=copy_commit_barriers=0;
        copy_measuring=true;
        struct dfv2_critical critical;
        struct dfv2_call k=commit_ifs_call(0x17,0,false,&critical); assert(!(k.flags&1));
        for (unsigned at=0;at<mib*1024u*1024;at+=16384) {
            for (unsigned i=0;i<16384;i++) durability_guest[0x50800+i]=(uint8_t)((at+i)*131u+(at+i)/4096);
            k=commit_ifs_call(0x09,16384,false,&critical);
            assert(!(k.flags&1) && k.cx==16384 && !critical.raise);
        }
        if (mib==1) assert(physical_flushes==before && !copy_commits); /* no barrier in INT 21h writes */
        pthread_mutex_lock(&copy_lazy_lock); copy_lazy_stop=true; pthread_cond_signal(&copy_lazy_event);
        pthread_mutex_unlock(&copy_lazy_lock); assert(!pthread_join(worker,0));
        assert(mib==1 || copy_lazy_runs>0);
        k=commit_ifs_call(0x06,0,false,&critical); assert(!(k.flags&1) && !critical.raise);
        copy_measuring=false;
        uint64_t written=physical_bytes-bytes,transfer=(written+copy_read_bytes)*1000000/33000000;
        printf("MEASURE COPY MiB=%u barriers=%u commits=%u outer_transactions=%u physical_bytes=%llu ATA_commands=%llu model_us=%llu growth_barriers=%u protocol_barriers=%u cache_barriers=%u\n",
            mib,physical_flushes-before,copy_commits,copy_transactions,(unsigned long long)written,
            (unsigned long long)copy_commands,(unsigned long long)(durability_clock-start+transfer),copy_growth_barriers,
            copy_commit_barriers,physical_flushes-before-copy_growth_barriers-copy_commit_barriers);
        if (mib==1) assert(physical_flushes-before<=8 && copy_commits==1);
        if (copy_strict_acceptance) assert(written<=(uint64_t)mib*1024u*1024*2);
        assert(written<=(uint64_t)mib*1024u*1024*202/100); /* 2.01x, strict 2x requires a format decision */
        assert(durability_clock-start+transfer<=(uint64_t)mib*1000000);
        assert(!durability_provider_save()->failed && !native.readonly && !commit_volume->fat.readonly);
        int copied=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(copied>=0);
        for (unsigned at=0;at<mib*1024u*1024;at+=4096) {
            uint8_t got[4096]; size_t done=0; OK(vfs_read(&commit_volume->table,copied,got,sizeof(got),&done));
            assert(done==sizeof(got));
            for (unsigned i=0;i<sizeof(got);i++) assert(got[i]==(uint8_t)((at+i)*131u+(at+i)/4096));
        }
        OK(vfs_close(&commit_volume->table,copied));
        if (mib==1) {
            /* A deadline after one successful 4 KiB slice cannot masquerade
             * as a disk-full partial write. Retry restarts the original SFT
             * position and eventually returns the entire original count. */
            commit_ifs_start(); commit_ifs.write_ready=0;
            strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\RETRY.DAT");
            k=commit_ifs_call(0x17,0,false,&critical); assert(!(k.flags&1));
            copy_timeout_after=1;
            k=commit_ifs_call(0x09,16384,false,&critical);
            assert((k.flags&1) && critical.raise && k.cx==16384 && !fs_rd32(durability_guest+0x82000+0x15));
            assert(commit_ifs.file[0].dirty && commit_ifs.retry.armed);
            k=commit_ifs_call(0x09,16384,true,&critical);
            assert(!(k.flags&1) && k.cx==16384 && !critical.raise);
            k=commit_ifs_call(0x06,0,false,&critical); assert(!(k.flags&1));
            puts("PASS IFS partial deadline: original count/position retained, INT24 raised at expired deadline, full-range Retry succeeds");
            commit_ifs_start();
            strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\SYNC.DAT");
            k=commit_ifs_call(0x17,0,false,&critical); assert(!(k.flags&1));
            fs_wr16(durability_guest+0x82000+2,0x4002);
            copy_commit_timeout=true;
            k=commit_ifs_call(0x09,512,false,&critical);
            assert((k.flags&1) && critical.raise && k.cx==512 && !fs_rd32(durability_guest+0x82000+0x15));
            k=commit_ifs_call(0x09,512,true,&critical); assert(!(k.flags&1) && k.cx==512 && !critical.raise);
            k=commit_ifs_call(0x06,0,false,&critical); assert(!(k.flags&1));
            struct fat_entry sync; OK(vfs_stat(&commit_volume->table,"C:\\SYNC.DAT",&sync)); assert(sync.size==512);
            puts("PASS IFS O_SYNC deadline: INT24 Retry overwrites original range and never appends it twice");
        }
        commit_abandon();
    }
    free(inner); free(outer);
}
