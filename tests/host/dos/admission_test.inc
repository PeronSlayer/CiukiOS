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
    OK(dos_file_volume_abandon(commit_volume)); free(commit_volume); commit_volume=0;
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
        commit_setup(); commit_ifs_start(); commit_ifs.write_ready=copy_ready; commit_ifs.ops.pause=copy_pause;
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
static void admission_tests(void) { admission_close_test(); admission_shrink_test(); admission_slice_test(); admission_gap_test(); }
