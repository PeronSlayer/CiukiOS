/* Amendment 9: production admission, close and resumable tail reclamation.
 * SPDX-License-Identifier: GPL-2.0-only */
int durability_provider_orderly_close(void);
bool durability_provider_data_loss(void);
bool durability_provider_owned(void);
static void admission_fsck(struct blkdev *p) {
    const char *path="build/host/dos/a9-shrink.img";
    FILE *f=fopen(path,"wb"); assert(f);
    uint8_t *bytes=malloc(65536); assert(bytes);
    for (unsigned at=0;at<131072;at+=128) {
        OK(p->read(p,at,128,bytes)); assert(fwrite(bytes,1,65536,f)==65536);
    }
    free(bytes); assert(!fclose(f));
    /* Synthetic host fixture only, removed immediately after the independent
     * oracle. Never reads/copies a canonical OS image or physical disk. */
    int status=system("fsck.fat -n build/host/dos/a9-shrink.img > build/codex/fx-dosperf10-shrink-fsck.log 2>&1");
    assert(!remove(path)); assert(status==0);
}
static void admission_sealed_fsck(void) {
    /* Inspect sealed replay before a writable mount marks it dirty again. */
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,system_device.capacity,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *p=durability_provider_open(&space,&id);
    assert(durability_provider_save()->sealed); admission_fsck(p);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
}
static void admission_close_test(void) {
    commit_setup(); struct dos_save *s=durability_provider_save();
    OK(dos_file_volume_flush(commit_volume)); unsigned baseline_rows=s->rows;
    struct blkdev *p=commit_volume->provider;
    uint8_t sector[512]; memset(sector,0x9d,sizeof(sector));
    for (unsigned i=0;i<128;i++) OK(p->write(p,7000+i,1,sector));
    assert(native.capacity_reserved);
    int filler=vfs_open(&table,"C:\\FILL.BIN",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(filler>=0);
    uint8_t fill[4096]={0}; size_t done;
    for (;;) {
        uint32_t available=native.free_clusters-native.capacity_reserved;
        if (!available) break;
        size_t n=(size_t)available*512; if (n>sizeof(fill)) n=sizeof(fill);
        OK(vfs_write(&table,filler,fill,n,&done)); assert(done==n);
    }
    assert(native.free_clusters==native.capacity_reserved);
    assert(vfs_write(&table,filler,fill,512,&done)==-FS_ENOSPC && !done);
    OK(vfs_close(&table,filler));
    unsigned acknowledged=128; int e;
    while (!(e=p->write(p,7000+acknowledged,1,sector))) acknowledged++;
    assert(e==-FS_ENOSPC && s->full && !s->failed && !s->readonly);
    assert(s->pending==acknowledged); /* rejected record made no mutation */
    /* The production orderly path commits data, then publishes clean FAT
     * flags, then seals the journal. No filler or reservation is freed. */
    OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
    OK(durability_provider_orderly_close());
    assert(!durability_provider_data_loss() && !durability_provider_owned() && !native.capacity_reserved);
    assert(!s->buffer && !s->frozen && !s->index_pages && s->sealed);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    (void)durability_provider_open(&space,&id);
    s=durability_provider_save(); assert(s->sealed && s->rows==baseline_rows+acknowledged);
    uint8_t got[512];
    for (unsigned i=0;i<acknowledged;i++) { OK(s->io.read(s->io.arg,s->index[(7000+i)/1024][(7000+i)%1024],got,512)); assert(!memcmp(got,sector,512)); }
    assert(dos_save_read(s,7000+acknowledged,got)==-FS_ENOENT);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    printf("PASS reserved outer ENOSPC: acknowledged=%u rejected_upfront=1 production_orderly_close=sealed data_loss=0 replay=exact no_space_freed=1\n",acknowledged);

    commit_setup(); p=commit_volume->provider; OK(p->write(p,7001,1,sector));
    struct fs_request_scope scope; struct vfs_request request={.deadline=durability_clock+30000000,.now=durability_wall,.pause=durability_pause};
    fs_request_enter(&scope,&request); copy_commit_timeout=true;
    assert(durability_provider_orderly_close()==-VFS_ETIMEOUT); fs_request_leave(&scope);
    s=durability_provider_save(); assert(durability_provider_owned() && s->buffer && s->pending && !durability_provider_data_loss());
    OK(dos_file_volume_abandon(commit_volume)); assert(!p->fat_window); free(commit_volume); commit_volume=0;
    OK(durability_provider_orderly_close()); assert(!durability_provider_data_loss());
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS retryable production close: timeout retains table, handles, batch and index; retry seals without data loss");
}
static int (*shrink_admit_real)(void *,unsigned);
static unsigned shrink_admissions,shrink_interrupts;
static int shrink_admit(void *arg,unsigned n) {
    if (++shrink_admissions%128u==0) { shrink_interrupts++; return -FS_EAGAIN; }
    return shrink_admit_real(arg,n);
}
static void admission_shrink_test(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    int h=vfs_open(&commit_volume->table,"C:\\LARGE.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    uint32_t initial=commit_volume->fat.free_clusters;
    OK(vfs_dos_resize(&commit_volume->table,h,12u*1024*1024));
    uint8_t data[512]; memset(data,0x6d,sizeof(data)); size_t done;
    OK(vfs_write(&commit_volume->table,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    OK(vfs_commit(&commit_volume->table,h));
    struct dos_save *s=durability_provider_save(); uint32_t before=s->end;
    unsigned cb=(unsigned)commit_volume->fat.spc*512;
    shrink_admit_real=commit_volume->fat.logical_admit; commit_volume->fat.logical_admit=shrink_admit;
    shrink_admissions=shrink_interrupts=0; unsigned drains=0; int e;
    while ((e=vfs_dos_resize(&commit_volume->table,h,6u*1024*1024))==-FS_EAGAIN) {
        OK(dos_file_volume_flush(commit_volume)); drains++;
    }
    OK(e); commit_volume->fat.logical_admit=shrink_admit_real;
    assert(drains>=10 && drains==shrink_interrupts);
    OK(vfs_commit(&commit_volume->table,h));
    assert(s->end-before<128u*1024 && !commit_volume->table.handles[h]->node->shrink.phase);
    assert(commit_volume->fat.free_clusters==initial-6u*1024*1024/cb);
    struct fat_entry entry; OK(vfs_handle_stat(&commit_volume->table,h,&entry,0)); assert(entry.size==6u*1024*1024);
    unsigned clusters=0; uint32_t c=entry.first;
    while (c>=2 && c<0xfff8) { assert(++clusters<=entry.size/cb); OK(fat_get_cluster(&commit_volume->fat,c,&c)); }
    assert(clusters==entry.size/cb);
    OK(vfs_close(&commit_volume->table,h)); OK(fat_scan(&commit_volume->fat));
    assert(!commit_volume->fat.lost_clusters && !commit_volume->fat.readonly);
    uint32_t growth=s->end-before;
    commit_abandon(); commit_reopen();
    assert(!commit_volume->fat.repaired_lost && !commit_volume->fat.repaired_copies);
    OK(vfs_stat(&commit_volume->table,"C:\\LARGE.DAT",&entry)); assert(entry.size==6u*1024*1024);
    h=vfs_open(&commit_volume->table,"C:\\LARGE.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
    uint8_t got[512]; OK(vfs_read(&commit_volume->table,h,got,sizeof(got),&done)); assert(done==512 && !memcmp(got,data,512));
    OK(vfs_close(&commit_volume->table,h));
    h=vfs_open(&commit_volume->table,"C:\\LARGE.DAT",VFS_READ|VFS_WRITE,VFS_DENY_ALL,0); assert(h>=0);
    shrink_admissions=shrink_interrupts=0; commit_volume->fat.logical_admit=shrink_admit;
    assert(vfs_dos_resize(&commit_volume->table,h,1024u*1024)==-FS_EAGAIN);
    assert(commit_volume->table.handles[h]->node->shrink.phase>=3);
    commit_volume->fat.logical_admit=shrink_admit_real;
    struct blkdev *oracle=commit_volume->provider;
    OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
    admission_fsck(oracle);
    OK(durability_provider_orderly_close()); assert(!durability_provider_data_loss());
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    commit_reopen();
    OK(vfs_stat(&commit_volume->table,"C:\\LARGE.DAT",&entry)); assert(entry.size==1024u*1024);
    assert(!commit_volume->fat.repaired_lost && !commit_volume->fat.repaired_copies);
    OK(fat_scan(&commit_volume->fat)); assert(!commit_volume->fat.lost_clusters);
    commit_abandon();
    puts("PASS orderly volume close: interrupted shrink finishes before node retirement, independent fsck.fat=clean, sealed replay has no lost clusters or data-loss flag");
    printf("PASS resumable nonzero shrink: 12MiB->6MiB drains=%u journal_bytes=%u retained_chain=exact lost_clusters=0 fsck=clean replay=exact\n",drains,growth);
}
static void admission_slice_test(void) {
    for (unsigned room=0;room<=8;room++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        commit_ifs_start(); commit_ifs.write_ready=copy_ready; commit_ifs.ops.pause=copy_pause;
        struct dfv2_critical c; struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
        for (unsigned i=0;i<4096;i++) durability_guest[0x50800+i]=(uint8_t)(0x80u+i/512u);
        pthread_t worker; copy_lazy_due=copy_lazy_stop=false;
        assert(!pthread_create(&worker,0,copy_lazy,0));
        unsigned errors=copy_capacity_errors; copy_slice_room=(int)room;
        k=commit_ifs_call(0x09,4096,false,&c);
        assert(!(k.flags&1) && k.cx==4096 && !c.raise && copy_capacity_errors==errors+1);
        k=commit_ifs_call(0x06,0,false,&c); assert(!(k.flags&1));
        pthread_mutex_lock(&copy_lazy_lock); copy_lazy_stop=true; pthread_cond_signal(&copy_lazy_event);
        pthread_mutex_unlock(&copy_lazy_lock); assert(!pthread_join(worker,0));
        struct dos_save *s=durability_provider_save(); unsigned records[8]={0};
        uint8_t block[512];
        for (uint32_t at=512;at<s->committed;) {
            OK(s->io.read(s->io.arg,at,block,512));
            if (!memcmp(block,"CSDAT01",8)) {
                OK(s->io.read(s->io.arg,at+512,block,512));
                if (block[0]>=0x80 && block[0]<0x88) {
                    for (unsigned i=1;i<512;i++) assert(block[i]==block[0]);
                    records[block[0]-0x80]++;
                }
                at+=1024;
            } else { assert(!memcmp(block,"CSCOM01",8)); at+=512; }
        }
        for (unsigned i=0;i<8;i++) assert(records[i]==1);
        commit_abandon(); commit_reopen();
        int h=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
        uint8_t got[4096]; size_t n; OK(vfs_read(&commit_volume->table,h,got,sizeof(got),&n)); assert(n==4096);
        for (unsigned i=0;i<4096;i++) assert(got[i]==(uint8_t)(0x80u+i/512u));
        OK(vfs_close(&commit_volume->table,h)); commit_abandon();
    }
    puts("PASS 4KiB slice admission: capacity after sectors 0..8 rejects before mutation; one record per offset-distinct sector; exact position/count/data/replay");
}
static void admission_gap_test(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    int h=vfs_open(&commit_volume->table,"C:\\GAP.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    unsigned initial=commit_volume->fat.free_clusters,drains=0;
    const unsigned at=2u*1024*1024+17;
    uint64_t position; OK(vfs_seek(&commit_volume->table,h,at,VFS_SEEK_SET,&position));
    uint8_t data[4096]; memset(data,0x66,sizeof(data)); size_t done; int e;
    while ((e=vfs_write(&commit_volume->table,h,data,sizeof(data),&done))==-FS_EAGAIN) {
        assert(!done); OK(dos_file_volume_flush(commit_volume)); drains++;
    }
    OK(e); assert(done==sizeof(data) && drains);
    OK(vfs_commit(&commit_volume->table,h));
    struct fat_entry entry; OK(vfs_handle_stat(&commit_volume->table,h,&entry,&position));
    assert(entry.size==at+sizeof(data) && position==entry.size);
    assert(commit_volume->fat.free_clusters==initial-(entry.size+4095u)/4096u);
    assert(durability_provider_save()->end<=(uint64_t)entry.size*203u/100u);
    OK(vfs_seek(&commit_volume->table,h,at,VFS_SEEK_SET,&position));
    uint8_t got[4096]; OK(vfs_read(&commit_volume->table,h,got,sizeof(got),&done));
    assert(done==sizeof(data) && !memcmp(got,data,sizeof(data)));
    OK(vfs_close(&commit_volume->table,h)); OK(fat_scan(&commit_volume->fat));
    assert(!commit_volume->fat.lost_clusters && !commit_volume->fat.readonly);
    commit_abandon();
    puts("PASS admitted gap: 2MiB+17 seek/4KiB write, bounded zero initialization across drains, exact position/data/cluster count, journal amplification <=2.03x");
}
static int (*reclaim_write_real)(struct blkdev *,uint64_t,uint32_t,const void *);
static struct fat_shrink *reclaim_cursor;
static uint32_t reclaim_interrupted;
static int reclaim_write(struct blkdev *p,uint64_t lba,uint32_t count,const void *data) {
    struct fat_volume *f=&commit_volume->fat;
    if (!reclaim_interrupted && reclaim_cursor->phase==4 && f->mirror_pending && !f->mirror_value &&
        lba==f->reserved+f->fat_sectors+(uint64_t)reclaim_cursor->tail*2u/512u) {
        /* The active FAT is already free; the second actual mirror write
         * has not happened. This is not an admission-boundary injection. */
        reclaim_interrupted=reclaim_cursor->tail; return -FS_EAGAIN;
    }
    return reclaim_write_real(p,lba,count,data);
}
static void admission_reclaim_mirror_test(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    struct vfs_table *t=&commit_volume->table;
    struct fat_volume *f=&commit_volume->fat;
    unsigned cb=f->spc*512u,initial=f->free_clusters;
    int h=vfs_open(t,"C:\\SHRINK.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    OK(vfs_dos_resize(t,h,16u*cb)); OK(vfs_commit(t,h));
    reclaim_cursor=&t->handles[h]->node->shrink; reclaim_interrupted=0;
    struct blkdev *p=commit_volume->provider;
    reclaim_write_real=p->write; p->write=reclaim_write;
    assert(vfs_dos_resize(t,h,cb)==-FS_EAGAIN);
    p->write=reclaim_write_real;
    assert(reclaim_interrupted && f->mirror_pending && reclaim_cursor->phase==4);
    assert(f->free_clusters==initial-16 && f->reclaim_shrink==reclaim_cursor);
    uint32_t next=reclaim_cursor->next;
    OK(dos_file_volume_flush(commit_volume)); /* drain and repair on another operation */
    assert(!f->mirror_pending && !f->reclaim_shrink && reclaim_cursor->phase==3 && reclaim_cursor->tail==next);
    /* Repair retires the pair once, including its coalesced first-copy
     * Retry, leaving exactly two credits for each of the 14 tail clusters. */
    assert(reclaim_cursor->credit==28 && durability_provider_save()->held_sectors==28);
    assert(f->free_clusters==initial-15);
    f->next_free=reclaim_interrupted;
    int other=vfs_open(t,"C:\\OWNER.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(other>=0);
    uint8_t data[4096]; memset(data,0xc7,sizeof(data)); size_t done;
    OK(vfs_write(t,other,data,sizeof(data),&done)); assert(done==sizeof(data));
    struct fat_entry owner; OK(vfs_handle_stat(t,other,&owner,0)); assert(owner.first==reclaim_interrupted);
    assert(f->free_clusters==initial-16);
    OK(vfs_dos_resize(t,h,cb)); OK(vfs_commit(t,h));
    uint32_t link; OK(fat_get_cluster(f,reclaim_interrupted,&link)); assert(link>=0xfff8);
    assert(f->free_clusters==initial-2 && !reclaim_cursor->phase);
    OK(vfs_close(t,h)); OK(vfs_close(t,other));
    OK(fat_scan(f)); assert(!f->lost_clusters && !f->repaired_lost && !f->repaired_copies);
    OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
    admission_fsck(p);
    OK(durability_provider_orderly_close()); assert(!durability_provider_data_loss());
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    commit_reopen(); t=&commit_volume->table; f=&commit_volume->fat;
    assert(!f->repaired_lost && !f->repaired_copies && f->free_clusters==initial-2);
    other=vfs_open(t,"C:\\OWNER.DAT",VFS_READ,VFS_DENY_ALL,0); assert(other>=0);
    uint8_t got[4096]; OK(vfs_read(t,other,got,sizeof(got),&done)); assert(done==sizeof(got) && !memcmp(got,data,sizeof(got)));
    OK(vfs_handle_stat(t,other,&owner,0)); assert(owner.first==reclaim_interrupted);
    OK(vfs_close(t,other)); OK(fat_scan(f)); assert(!f->lost_clusters);
    commit_abandon();
    puts("PASS interrupted shrink mirror: actual second-copy write fails, drain/repair reconciles cursor/free count, new owner reuses cluster, resume preserves ownership/data, replay exact and independent fsck clean");
}
static int (*close_write_real)(struct blkdev *,uint64_t,uint32_t,const void *);
static unsigned close_cut; /* before/after the actual second clean-flag write */
static int close_write(struct blkdev *p,uint64_t lba,uint32_t count,const void *data) {
    struct fat_volume *f=&commit_volume->fat;
    if (close_cut && durability_provider_save()->closing && lba==f->reserved+f->fat_sectors &&
        (fs_rd16((const uint8_t *)data+2)&0x8000u)) {
        unsigned cut=close_cut; close_cut=0;
        if (cut==2) { int e=close_write_real(p,lba,count,data); if (e) return e; }
        return -FS_EAGAIN;
    }
    return close_write_real(p,lba,count,data);
}
static void admission_close_alignment_test(void) {
    enum { SECTORS=65528 }; /* real FAT16 with 4 KiB outer clusters */
    uint8_t *disk=malloc((size_t)SECTORS*512); assert(disk);
    for (unsigned drained=0;drained<2;drained++) for (unsigned alignment=0;alignment<8;alignment++) {
        format(disk,SECTORS); disk[13]=8; format(base_disk,DISK_SECTORS);
        system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
            .capacity=SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=disk};
        OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SECTORS,true));
        assert(native.type==16 && native.spc==8);
        vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
        OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
        int base=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(base>=0);
        size_t done; OK(vfs_write(&table,base,base_disk,sizeof(base_disk),&done)); assert(done==sizeof(base_disk));
        OK(vfs_commit(&table,base)); OK(vfs_close(&table,base));
        struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
        struct blkdev *p=durability_provider_open(&space,&id); durability_provider_buffer();
        commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
        OK(dos_file_volume_open(commit_volume,&cache,p,true)); durability_provider_bind(commit_volume);
        struct dos_save *s=durability_provider_save();
        s->quota=65536u+alignment*512u;
        /* DATA records are 1024 bytes; one preliminary marker chooses
         * either parity before filling to the exact promised endpoint. */
        if (s->end%1024u!=s->quota%1024u) OK(dos_file_volume_flush(commit_volume));
        uint8_t data[4096]; memset(data,0x57,sizeof(data));
        unsigned acknowledged=0; int e;
        while (!(e=p->write(p,7000+acknowledged,1,data))) acknowledged++;
        assert(e==-FS_ENOSPC && acknowledged && s->end+3072u==s->quota);
        if (drained) OK(dos_file_volume_flush(commit_volume));
        uint32_t capacity=s->capacity_end,promised=s->quota;
        /* The temporary quota chose an exact promise without 64 KiB growth
         * slack. Restore the desktop quota: close is constrained solely by
         * the genuinely exhausted outer FAT, not by a synthetic quota. */
        s->quota=DOS_SAVE_DESKTOP_QUOTA;
        int filler=vfs_open(&table,"C:\\FILL.BIN",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(filler>=0);
        while (native.free_clusters>native.capacity_reserved) {
            OK(vfs_write(&table,filler,data,sizeof(data),&done)); assert(done==sizeof(data));
        }
        assert(vfs_write(&table,filler,data,512,&done)==-FS_ENOSPC && !done);
        OK(vfs_close(&table,filler));
        close_write_real=p->write; p->write=close_write; close_cut=1+drained;
        assert(dos_file_volume_close(commit_volume)==-FS_EAGAIN && !close_cut);
        assert(commit_volume->table_ready && commit_volume->fat.unmount_phase==2 && s->close_markers==1);
        assert(dos_file_volume_flush(commit_volume)==-FS_EBUSY && s->close_markers==1);
        OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
        p->write=close_write_real;
        assert(s->closing && s->close_end==promised && s->capacity_end==capacity && !s->close_sectors);
        OK(durability_provider_orderly_close());
        assert(s->sealed && s->committed==promised && !s->close_markers && !durability_provider_data_loss());
        durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
        OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SECTORS,true));
        vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
        (void)durability_provider_open(&space,&id); s=durability_provider_save();
        assert(s->sealed && s->committed==promised);
        uint8_t got[512];
        for (unsigned i=0;i<acknowledged;i++) { OK(dos_save_read(s,7000+i,got)); assert(!memcmp(got,data,512)); }
        durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    }
    free(disk);
    puts("PASS close reservation matrix: 16 exhausted real outer FAT cases, 4KiB clusters, all 8 sector endpoint alignments/both marker parities, pending or already drained, retry before/after actual second clean-flag write, no fresh capacity, seal/replay exact");
}
void durability_teardown_handle(int);
int durability_teardown_destroy(bool);
bool durability_teardown_retained(int);
bool durability_teardown_dead(void);
static int teardown_admit(void *arg,unsigned n) {
    if (n && reclaim_cursor->phase>=3) return -FS_EAGAIN;
    return shrink_admit_real(arg,n);
}
static void admission_teardown_test(void) {
    commit_teardown_runtime=commit_large_inner=true; commit_setup();
    commit_teardown_runtime=commit_large_inner=false;
    struct vfs_table *t=&commit_volume->table;
    int h=vfs_open(t,"C:\\RETRY.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    durability_teardown_handle(h);
    uint8_t data[4096]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(i*37u+i/512u);
    size_t done; OK(vfs_write(t,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    OK(vfs_dos_resize(t,h,65536)); OK(vfs_commit(t,h));
    struct blkdev *p=commit_volume->provider;
    uint8_t acknowledged[512]; memset(acknowledged,0x9e,sizeof(acknowledged));
    OK(p->write(p,7001,1,acknowledged));
    reclaim_cursor=&t->handles[h]->node->shrink;
    shrink_admit_real=commit_volume->fat.logical_admit; commit_volume->fat.logical_admit=teardown_admit;
    assert(vfs_dos_resize(t,h,sizeof(data))==-FS_EAGAIN && reclaim_cursor->phase==3);
    /* These calls enter the actual dosvm_destroy -> dosvm_file_destroy ->
     * unified_release chain. No file/disk close or unmount callback is stubbed. */
    assert(durability_teardown_destroy(false)==-FS_EAGAIN);
    assert(durability_teardown_retained(h) && reclaim_cursor->phase==3);
    struct dos_save *s=durability_provider_save(); assert(s->committed && !s->pending && !s->failed);
    uint8_t got[512]; OK(dos_save_read(s,7001,got)); assert(!memcmp(got,acknowledged,512));
    commit_volume->fat.logical_admit=shrink_admit_real;
    struct fs_request_scope scope;
    struct vfs_request request={.deadline=durability_clock+30000000,.now=durability_wall,.pause=durability_pause};
    fs_request_enter(&scope,&request); copy_commit_timeout=true;
    assert(durability_teardown_destroy(false)==-VFS_ETIMEOUT); fs_request_leave(&scope);
    assert(durability_teardown_retained(h) && !reclaim_cursor->phase && s->pending);
    struct vfs_file_identity *foreign;
    OK(vfs_identity_get(t->vfs,&commit_volume->fat,&t->handles[h]->node->entry,&foreign));
    assert(durability_teardown_destroy(false)==-FS_EBUSY && durability_teardown_retained(h));
    vfs_identity_put(t->vfs,foreign);
    OK(durability_teardown_destroy(false)); commit_volume=0;
    assert(durability_teardown_dead() && s->sealed && !s->buffer && !s->frozen);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    p=durability_provider_open(&space,&id); admission_fsck(p); /* sealed replay, before a writable remount */
    durability_provider_buffer(); commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,p,true)); durability_provider_bind(commit_volume);
    t=&commit_volume->table;
    s=durability_provider_save(); OK(dos_save_read(s,7001,got)); assert(!memcmp(got,acknowledged,512));
    h=vfs_open(t,"C:\\RETRY.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
    uint8_t back[4096]; OK(vfs_read(t,h,back,sizeof(back),&done)); assert(done==sizeof(back) && !memcmp(back,data,sizeof(back)));
    struct fat_entry entry; OK(vfs_handle_stat(t,h,&entry,0)); assert(entry.size==sizeof(data));
    assert(!commit_volume->fat.repaired_lost && !commit_volume->fat.repaired_copies);
    OK(vfs_close(t,h)); commit_abandon();
    puts("PASS production unified teardown: shrink admission failure and commit timeout retain runtime/mount/handles/shrink/journal/commitment, retry completes dosvm_destroy without forced close/data loss; all acknowledged bytes replay and independent fsck clean");
}
static uint64_t ordinary_mirror_sector;
static unsigned ordinary_mirror_cuts,ordinary_mirror_repairs;
static int ordinary_mirror_write(struct blkdev *p,uint64_t lba,uint32_t count,const void *data) {
    if (lba==ordinary_mirror_sector) {
        struct dos_save *s=durability_provider_save();
        assert(!s->closing && s->close_sectors==2);
        if (!ordinary_mirror_cuts++) return -FS_EAGAIN;
        unsigned pending=s->pending;
        int e=close_write_real(p,lba,count,data);
        if (!e) { assert(s->pending==pending+1); ordinary_mirror_repairs++; }
        return e;
    }
    return close_write_real(p,lba,count,data);
}
static void admission_ordinary_mirror_close_test(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    struct fat_volume *f=&commit_volume->fat; struct vfs_table *t=&commit_volume->table;
    f->next_free=1024; /* different FAT sector from the clean flags */
    int h=vfs_open(t,"C:\\REMOVE.DAT",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    OK(vfs_dos_resize(t,h,4096)); struct fat_entry entry;
    OK(vfs_handle_stat(t,h,&entry,0)); assert(entry.first==1024);
    OK(vfs_close(t,h)); OK(dos_file_volume_flush(commit_volume));
    struct dos_save *s=durability_provider_save(); assert(!s->pending);
    struct blkdev *p=commit_volume->provider;
    ordinary_mirror_sector=f->reserved+f->fat_sectors+entry.first*2u/512u;
    ordinary_mirror_cuts=ordinary_mirror_repairs=0;
    close_write_real=p->write; p->write=ordinary_mirror_write;
    assert(vfs_delete(t,"C:\\REMOVE.DAT")==-FS_EAGAIN);
    assert(f->mirror_pending && !s->closing && s->pending);
    /* The missing sector has no active record: its repair must append one,
     * rather than coalesce into an existing clean-flag record. */
    struct fs_request_scope scope;
    struct vfs_request request={.deadline=durability_clock+30000000,.now=durability_wall,.pause=durability_pause};
    fs_request_enter(&scope,&request); copy_commit_timeout=true;
    assert(dos_file_volume_close(commit_volume)==-VFS_ETIMEOUT); fs_request_leave(&scope);
    assert(ordinary_mirror_repairs==1 && !f->mirror_pending && !s->closing && s->close_sectors==2);
    OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
    p->write=close_write_real;
    assert(s->closing && !s->close_sectors && s->close_markers==1);
    OK(durability_provider_orderly_close()); assert(s->sealed && !durability_provider_data_loss());
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    admission_sealed_fsck(); commit_reopen();
    assert(vfs_stat(&commit_volume->table,"C:\\REMOVE.DAT",&entry)==-FS_ENOENT);
    OK(fat_scan(&commit_volume->fat)); assert(!commit_volume->fat.lost_clusters && !commit_volume->fat.repaired_copies);
    commit_abandon();
    puts("PASS ordinary mirror close: actual second FAT write absent from active buffer, repair appends before close budget, initial-commit timeout/retry preserves both clean records, sealed replay and fsck clean");
}
static void admission_seal_retry_test(void) {
    commit_teardown_runtime=commit_large_inner=true; commit_setup();
    commit_teardown_runtime=commit_large_inner=false;
    struct vfs_table *t=&commit_volume->table;
    int h=vfs_open(t,"C:\\SEALED.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    durability_teardown_handle(h);
    uint8_t data[4096]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(i*19u+i/512u);
    size_t done; OK(vfs_write(t,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    struct dos_save *s=durability_provider_save();
    copy_seal_timeout=true;
    assert(durability_teardown_destroy(false)==-VFS_ETIMEOUT && !copy_seal_timeout);
    assert(durability_teardown_retained(h) && s->frozen && !s->sealed && !s->failed);
    assert(commit_volume->fat.unmount_phase==3 && !s->close_sectors && !s->close_markers);
    OK(durability_teardown_destroy(false)); commit_volume=0;
    assert(durability_teardown_dead() && s->sealed && !s->buffer && !s->frozen);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    admission_sealed_fsck(); commit_reopen(); t=&commit_volume->table;
    h=vfs_open(t,"C:\\SEALED.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
    uint8_t back[4096]; OK(vfs_read(t,h,back,sizeof(back),&done)); assert(done==sizeof(back) && !memcmp(back,data,sizeof(back)));
    OK(vfs_close(t,h)); commit_abandon();
    puts("PASS production final-seal timeout: actual journal flush fails with frozen seal, entire unified ownership retained, Retry seals before retirement, acknowledged offset-distinct bytes replay and fsck clean");
}
static bool teardown_fill;
static unsigned teardown_capacity_rejections;
static int teardown_full_admit(void *arg,unsigned n) {
    if (n && reclaim_cursor->phase>=3 && !teardown_fill) {
        teardown_fill=true;
        struct dos_storage_scope scope; dos_storage_enter(&scope,0);
        struct blkdev *p=commit_volume->provider;
        uint8_t data[512]={0x42}; unsigned at=50000; int e;
        while (!(e=p->write(p,at++,1,data))) { }
        assert(e==-FS_EAGAIN && durability_provider_save()->pending==3584);
        dos_storage_leave(&scope);
    }
    int e=shrink_admit_real(arg,n);
    if (e==-FS_EAGAIN) teardown_capacity_rejections++;
    return e;
}
static void admission_teardown_capacity_test(void) {
    commit_teardown_runtime=commit_large_inner=true; commit_setup();
    commit_teardown_runtime=commit_large_inner=false;
    struct vfs_table *t=&commit_volume->table; struct fat_volume *f=&commit_volume->fat;
    unsigned initial=f->free_clusters;
    int h=vfs_open(t,"C:\\DRAIN.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    durability_teardown_handle(h);
    uint8_t data[4096]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(i*11u+i/512u);
    size_t done; OK(vfs_write(t,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    OK(vfs_dos_resize(t,h,65536)); OK(vfs_commit(t,h));
    reclaim_cursor=&t->handles[h]->node->shrink;
    shrink_admit_real=f->logical_admit; f->logical_admit=teardown_full_admit;
    teardown_fill=false; teardown_capacity_rejections=0;
    assert(vfs_dos_resize(t,h,sizeof(data))==-FS_EAGAIN && reclaim_cursor->phase==3);
    struct dos_save *s=durability_provider_save(); uint32_t committed=s->committed;
    assert(teardown_fill && s->pending==3584);
    /* Keep the full-buffer admission callback installed throughout Retry.
     * No external flush, supervisor tick or removed rejection helps it. */
    OK(durability_teardown_destroy(false)); commit_volume=0;
    assert(teardown_capacity_rejections>=2 && durability_teardown_dead() && s->sealed && s->committed>committed);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    admission_sealed_fsck(); commit_reopen(); t=&commit_volume->table; f=&commit_volume->fat;
    assert(f->free_clusters==initial-1 && !f->repaired_lost && !f->repaired_copies);
    h=vfs_open(t,"C:\\DRAIN.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
    struct fat_entry entry; OK(vfs_handle_stat(t,h,&entry,0)); assert(entry.size==sizeof(data));
    uint8_t back[4096]; OK(vfs_read(t,h,back,sizeof(back),&done)); assert(done==sizeof(back) && !memcmp(back,data,sizeof(back)));
    OK(vfs_close(t,h)); OK(fat_scan(f)); assert(!f->lost_clusters);
    commit_abandon();
    puts("PASS STOPPING unified shrink: real 3584-sector buffer pressure persists until teardown repairs/freezes/drains, Retry completes without external help, exact free count/data/replay and fsck clean");
}
#include "obligation_test.inc"
static void admission_tests(void) { admission_close_test(); admission_shrink_test(); admission_slice_test(); admission_gap_test(); admission_reclaim_mirror_test(); admission_close_alignment_test(); admission_teardown_test(); admission_ordinary_mirror_close_test(); admission_seal_retry_test(); admission_teardown_capacity_test(); obligation_tests(); }
