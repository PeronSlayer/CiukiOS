/* Amendment 12: exhausted outer storage cannot strand admitted work.
 * Production FAT/provider/journal/close, with faults at actual sector calls.
 * SPDX-License-Identifier: GPL-2.0-only */
static void obligation_fill_outer(void) {
    int h=vfs_open(&table,"C:\\FILL.BIN",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    uint8_t data[4096]={0}; size_t done;
    while (native.free_clusters>native.capacity_reserved) {
        unsigned n=(native.free_clusters-native.capacity_reserved)*512u;
        if (n>sizeof(data)) n=sizeof(data);
        OK(vfs_write(&table,h,data,n,&done)); assert(done==n);
    }
    assert(vfs_write(&table,h,data,512,&done)==-FS_ENOSPC && !done);
    OK(vfs_close(&table,h)); assert(native.free_clusters==native.capacity_reserved);
}
static void obligation_no_room(bool real) {
    struct dos_save *s=durability_provider_save();
    if (real) { s->quota=DOS_SAVE_DESKTOP_QUOTA; obligation_fill_outer(); }
    uint8_t data[512]={0x73}; unsigned at=70000; int e;
    while (!(e=commit_volume->provider->write(commit_volume->provider,at++,1,data))) { }
    assert(e==-FS_ENOSPC && !s->readonly && !s->failed);
}
static unsigned obligation_phase,obligation_cut,obligation_cluster;
static int (*obligation_write_next)(struct blkdev *,uint64_t,uint32_t,const void *);
static int (*obligation_flush_next)(struct blkdev *);
static int obligation_write(struct blkdev *p,uint64_t lba,uint32_t n,const void *data) {
    struct fat_volume *f=&commit_volume->fat;
    if (!obligation_cut) {
        bool hit=reclaim_cursor && reclaim_cursor->phase==obligation_phase;
        if (!reclaim_cursor) hit=f->mirror_pending && !f->mirror_value && f->mirror_cluster==obligation_cluster;
        if (hit && (obligation_phase!=4 || lba==f->reserved+f->fat_sectors+f->mirror_cluster*2u/512u)) {
            obligation_cut++; return -FS_EAGAIN;
        }
    }
    return obligation_write_next(p,lba,n,data);
}
static int obligation_flush(struct blkdev *p) {
    if (!obligation_cut && reclaim_cursor && reclaim_cursor->phase==obligation_phase) {
        obligation_cut++; return -FS_EAGAIN;
    }
    return obligation_flush_next(p);
}
static void obligation_arm(unsigned phase) {
    struct blkdev *p=commit_volume->provider;
    obligation_phase=phase; obligation_cut=0;
    obligation_write_next=p->write; obligation_flush_next=p->flush;
    p->write=obligation_write; p->flush=obligation_flush;
}
static void obligation_disarm(void) {
    commit_volume->provider->write=obligation_write_next;
    commit_volume->provider->flush=obligation_flush_next;
}
static void obligation_close(void) {
    struct dos_save *s=durability_provider_save();
    uint32_t capacity=s->capacity_end;
    OK(dos_file_volume_close(commit_volume)); free(commit_volume); commit_volume=0;
    assert(!s->held_sectors && s->capacity_end==capacity);
    OK(durability_provider_orderly_close());
    assert(s->sealed && !durability_provider_data_loss() && !native.capacity_reserved);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
    /* A completely full outer filesystem cannot fund a new writable
     * session's dirty flags. Inspect this sealed session without new writes. */
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *p=durability_provider_open(&space,&id); assert(durability_provider_save()->sealed);
    admission_fsck(p);
    commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,p,false)); durability_provider_bind(commit_volume);
    assert(!commit_volume->fat.repaired_lost && !commit_volume->fat.repaired_copies);
    OK(fat_scan(&commit_volume->fat)); assert(!commit_volume->fat.lost_clusters);
}
static int obligation_file(unsigned clusters) {
    struct fat_volume *f=&commit_volume->fat; f->next_free=1024;
    int h=vfs_open(&commit_volume->table,"C:\\OBLIG.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(h>=0);
    OK(vfs_dos_resize(&commit_volume->table,h,clusters*4096u));
    uint8_t data[4096]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(i*17u+i/512u);
    size_t done; OK(vfs_write(&commit_volume->table,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    OK(vfs_commit(&commit_volume->table,h));
    return h;
}
static void obligation_rejected_shrink(void) {
    for (unsigned real=0;real<2;real++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
        struct dos_save *s=durability_provider_save(); unsigned initial=commit_volume->fat.free_clusters;
        s->quota=s->end+3072u;
        obligation_no_room(real!=0);
        assert(vfs_dos_resize(t,h,4096)==-FS_ENOSPC);
        assert(!t->handles[h]->node->shrink.phase && !s->held_sectors);
        assert(t->handles[h]->node->entry.size==64u*4096u && commit_volume->fat.free_clusters==initial);
        obligation_close();
        struct fat_entry entry; OK(vfs_stat(&commit_volume->table,"C:\\OBLIG.DAT",&entry)); assert(entry.size==64u*4096u);
        commit_abandon();
    }
    puts("PASS rejected shrink: exact quota/real outer ENOSPC before publication leaves no cursor/credit, immediate orderly close seals original size/data, no lost clusters or repair, independent fsck clean");
}
static void obligation_shrink_phases(void) {
    const unsigned phases[]={1,6,2,7,4,3,8};
    for (unsigned real=0;real<2;real++) for (unsigned at=0;at<sizeof(phases)/sizeof(phases[0]);at++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
        struct fat_volume *f=&commit_volume->fat; unsigned initial=f->free_clusters;
        struct dos_save *s=durability_provider_save();
        /* Directory + EOF pair + 63 tail pairs. No rounded reservation slack. */
        s->quota=s->end+(1u+2u+63u*2u)*1536u+3072u;
        reclaim_cursor=&t->handles[h]->node->shrink; obligation_arm(phases[at]);
        assert(vfs_dos_resize(t,h,4096)==-FS_EAGAIN && obligation_cut==1);
        obligation_disarm(); assert(reclaim_cursor->phase && s->held_sectors<=129);
        obligation_no_room(real!=0);
        obligation_close();
        f=&commit_volume->fat; t=&commit_volume->table;
        assert(f->free_clusters==initial+63);
        struct fat_entry entry; OK(vfs_stat(t,"C:\\OBLIG.DAT",&entry)); assert(entry.size==4096);
        h=vfs_open(t,"C:\\OBLIG.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
        uint8_t data[4096]; size_t done; OK(vfs_read(t,h,data,sizeof(data),&done)); assert(done==sizeof(data));
        for (unsigned i=0;i<sizeof(data);i++) assert(data[i]==(uint8_t)(i*17u+i/512u));
        OK(vfs_close(t,h)); commit_abandon();
    }
    puts("PASS shrink obligation matrix: 14 exact-quota/real-outer-exhaustion cuts at directory, directory barrier, EOF, EOF barrier, between reclaim mirrors, reclaim barrier and final barrier; immediate close spends owned credits, exact replay/data/free counts, zero debt and independent fsck clean");
}
static void obligation_delete_test(void) {
    const unsigned cuts[]={0,31,63};
    for (unsigned real=0;real<2;real++) for (unsigned at=0;at<3;at++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
        struct fat_entry entry; OK(vfs_handle_stat(t,h,&entry,0)); OK(vfs_close(t,h));
        struct fat_volume *f=&commit_volume->fat; unsigned initial=f->free_clusters;
        struct dos_save *s=durability_provider_save();
        s->quota=s->end+(1u+entry.lfn_count+64u*2u)*1536u+3072u;
        reclaim_cursor=0; obligation_cluster=entry.first+cuts[at]; obligation_arm(4);
        assert(vfs_delete(t,"C:\\OBLIG.DAT")==-FS_EAGAIN && obligation_cut==1);
        obligation_disarm(); assert(f->mirror_pending && f->deletion && s->held_sectors);
        assert(f->free_clusters==initial+cuts[at]);
        obligation_no_room(real!=0);
        obligation_close(); f=&commit_volume->fat;
        assert(f->free_clusters==initial+64 && !f->deletion);
        assert(vfs_stat(&commit_volume->table,"C:\\OBLIG.DAT",&entry)==-FS_ENOENT);
        commit_abandon();
    }
    puts("PASS interrupted multi-cluster deletion: first/middle/last actual FAT mirror cuts under exact quota and real outer exhaustion; volume-owned cursor drains on close, 64 clusters reclaimed exactly once, deletion sealed/replayed, zero lost clusters/debt and independent fsck clean");
}
static bool obligation_buffer_full;
static unsigned obligation_buffer_rejections;
static int (*obligation_admit_next)(void *,unsigned);
static int obligation_full_admit(void *arg,unsigned n) {
    struct fat_volume *f=&commit_volume->fat;
    if (n && f->deletion && f->publication_stage==FAT_P_RECLAIM && !obligation_buffer_full) {
        obligation_buffer_full=true;
        struct dos_storage_scope scope; dos_storage_enter(&scope,0);
        struct blkdev *p=commit_volume->provider; uint8_t data[512]={0x39}; unsigned at=50000; int e;
        while (!(e=p->write(p,at++,1,data))) { }
        assert(e==-FS_EAGAIN && durability_provider_save()->pending==3584);
        dos_storage_leave(&scope);
    }
    int e=obligation_admit_next(arg,n);
    if (e==-FS_EAGAIN) obligation_buffer_rejections++;
    return e;
}
static void obligation_delete_capacity(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    int h=obligation_file(64); OK(vfs_close(&commit_volume->table,h));
    struct fat_volume *f=&commit_volume->fat; unsigned initial=f->free_clusters;
    obligation_admit_next=f->logical_admit; f->logical_admit=obligation_full_admit;
    obligation_buffer_full=false; obligation_buffer_rejections=0;
    assert(vfs_delete(&commit_volume->table,"C:\\OBLIG.DAT")==-FS_EAGAIN && obligation_buffer_full);
    assert(f->deletion && durability_provider_save()->pending==3584);
    /* No removed rejection, lazy worker or external drain helps close. */
    obligation_close(); f=&commit_volume->fat;
    assert(obligation_buffer_rejections>=2 && f->free_clusters==initial+64);
    commit_abandon();
    puts("PASS stopped-VM deletion: real 3584-sector full buffer leaves a volume-owned cursor; close repairs/freezes/drains without external help, reclaims every cluster exactly once, zero credit/page debt and sealed replay/fsck clean");
}
/* Amendment 13: a coalesced publication, followed by a drain, must spend
 * the existing marker promise rather than acquire another at exhaustion. */
static void obligation_coalesced_drain(void) {
    for (unsigned real=0;real<2;real++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
        struct fat_volume *f=&commit_volume->fat; unsigned initial=f->free_clusters;
        struct blkdev *p=commit_volume->provider; struct dos_save *s=durability_provider_save();
        struct fat_entry entry; OK(vfs_handle_stat(t,h,&entry,0));
        uint32_t directory=f->root_sector+entry.index*32u/512u;
        uint8_t data[512]; OK(p->read(p,directory,1,data)); OK(p->write(p,directory,1,data));
        unsigned pending=s->pending; uint32_t before=s->end;
        /* Exact original promise: directory + EOF pair + 63 tail pairs,
         * two clean flags, an active marker and the final seal. */
        s->quota=before+129u*1536u+3072u;
        reclaim_cursor=&t->handles[h]->node->shrink; obligation_arm(6);
        assert(vfs_dos_resize(t,h,4096)==-FS_EAGAIN && obligation_cut==1);
        obligation_disarm();
        assert(reclaim_cursor->phase==6 && s->end==before && s->pending==pending);
        assert(reclaim_cursor->credit==128 && s->held_sectors==128);
        if (real) { s->quota=DOS_SAVE_DESKTOP_QUOTA; obligation_fill_outer(); }
        OK(dos_file_volume_flush(commit_volume));
        assert(s->end==before+512u && !s->pending && !s->frozen);
        obligation_no_room(false);
        obligation_close();
        assert(commit_volume->fat.free_clusters==initial+63);
        OK(vfs_stat(&commit_volume->table,"C:\\OBLIG.DAT",&entry)); assert(entry.size==4096);
        h=vfs_open(&commit_volume->table,"C:\\OBLIG.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
        uint8_t got[4096]; size_t done; OK(vfs_read(&commit_volume->table,h,got,sizeof(got),&done)); assert(done==sizeof(got));
        for (unsigned i=0;i<sizeof(got);i++) assert(got[i]==(uint8_t)(i*17u+i/512u));
        OK(vfs_close(&commit_volume->table,h)); commit_abandon();
    }
    puts("PASS coalesced shrink/drain: buffered directory, phase-6 barrier cut, exact quota/real outer exhaustion, immediate close spends existing markers/credits, sealed exact data/free counts, fsck clean");
}
static int unlink_error;
static unsigned unlink_rejections;
static int obligation_unlink_write(struct blkdev *p,uint64_t lba,uint32_t n,const void *data) {
    struct fat_volume *f=&commit_volume->fat;
    if (f->deletion && f->publication_stage==FAT_P_DELETE && !unlink_rejections) {
        unlink_rejections++; return unlink_error;
    }
    return obligation_write_next(p,lba,n,data);
}
static void obligation_unlink_retry(void) {
    const int errors[]={-FS_EAGAIN,-FS_ENOSPC,-VFS_ETIMEOUT};
    for (unsigned at=0;at<sizeof(errors)/sizeof(errors[0]);at++) {
        commit_large_inner=true; commit_setup(); commit_large_inner=false;
        int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
        OK(vfs_close(t,h)); struct fat_volume *f=&commit_volume->fat;
        unsigned initial=f->free_clusters,pages=fs_host_memory_live();
        struct dos_save *s=durability_provider_save();
        struct blkdev *p=commit_volume->provider;
        obligation_write_next=p->write; p->write=obligation_unlink_write;
        unlink_rejections=0; unlink_error=errors[at];
        assert(vfs_delete(t,"C:\\OBLIG.DAT")==errors[at] && unlink_rejections==1);
        p->write=obligation_write_next;
        assert(!f->deletion && !s->held_sectors && !f->mirror_pending && !f->readonly);
        assert(f->free_clusters==initial && fs_host_memory_live()==pages);
        struct fat_entry entry; OK(vfs_stat(t,"C:\\OBLIG.DAT",&entry)); assert(entry.size==64u*4096u);
        OK(vfs_delete(t,"C:\\OBLIG.DAT"));
        assert(!f->deletion && !s->held_sectors && !f->readonly && f->free_clusters==initial+64);
        obligation_close();
        assert(commit_volume->fat.free_clusters==initial+64);
        assert(vfs_stat(&commit_volume->table,"C:\\OBLIG.DAT",&entry)==-FS_ENOENT);
        commit_abandon();
    }
    puts("PASS pre-unlink Retry: EAGAIN/ENOSPC/timeout before short-entry write release deletion page/credit, visible entry retries once, 64 clusters reclaimed once, sealed replay/fsck clean");
}
static void obligation_dup_shrink(void) {
    commit_large_inner=true; commit_setup(); commit_large_inner=false;
    int h=obligation_file(64); struct vfs_table *t=&commit_volume->table;
    int source=vfs_open(t,"C:\\SOURCE.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(source>=0);
    struct fat_volume *f=&commit_volume->fat; unsigned initial=f->free_clusters;
    struct dos_save *s=durability_provider_save();
    struct vfs_description *old=t->handles[h],*from=t->handles[source];
    assert(old->refs==1 && old->node->refs==1);
    reclaim_cursor=&old->node->shrink; obligation_arm(3);
    assert(vfs_dos_resize(t,h,4096)==-FS_EAGAIN && obligation_cut==1);
    obligation_disarm(); assert(reclaim_cursor->phase==3 && s->held_sectors==124 && reclaim_cursor->credit==124);
    /* Replacement itself must be fallible; Retry retains the old mapping,
     * reference counts, cursor and reservation until completion. */
    obligation_arm(3);
    assert(vfs_dup(t,source,t,h)==-FS_EAGAIN && obligation_cut==1);
    obligation_disarm();
    assert(t->handles[h]==old && old->refs==1 && t->handles[source]==from && from->refs==1);
    assert(reclaim_cursor->phase && s->held_sectors==122 && reclaim_cursor->credit==122 && !f->readonly);
    assert(vfs_dup(t,source,t,h)==h);
    assert(t->handles[h]==from && from->refs==2 && !s->held_sectors && f->free_clusters==initial+63);
    obligation_close();
    assert(commit_volume->fat.free_clusters==initial+63);
    struct fat_entry entry; OK(vfs_stat(&commit_volume->table,"C:\\OBLIG.DAT",&entry)); assert(entry.size==4096);
    h=vfs_open(&commit_volume->table,"C:\\OBLIG.DAT",VFS_READ,VFS_DENY_ALL,0); assert(h>=0);
    uint8_t data[4096]; size_t done; OK(vfs_read(&commit_volume->table,h,data,sizeof(data),&done)); assert(done==sizeof(data));
    for (unsigned i=0;i<sizeof(data);i++) assert(data[i]==(uint8_t)(i*17u+i/512u));
    OK(vfs_close(&commit_volume->table,h)); commit_abandon();
    puts("PASS dup over last shrinking reference: failed replacement preserves mapping/cursor/credits, Retry finishes reclamation before release, zero reservation debt, exact replay/data/free counts and fsck clean");
}
static void obligation_tests(void) {
    unsigned pages=fs_host_memory_live();
    obligation_rejected_shrink(); obligation_shrink_phases(); obligation_delete_test(); obligation_delete_capacity();
    obligation_coalesced_drain(); obligation_unlink_retry(); obligation_dup_shrink();
    assert(fs_host_memory_live()==pages);
    puts("PASS obligation ownership: host page ledger returns exactly to its initial count after all exhausted-close/replay fixtures");
}
