/* F3-64 production VM provider, cache and resident accounting. Namespace
 * persistence/physical crash cuts run against real FAT/VFS separately.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct { struct dosvm *vm; uint8_t bytes[16384]; uint32_t size; } vm_save_disk;
static int vm_save_read(void *arg,uint32_t at,void *out,unsigned n)
{
    (void)arg; CHECK(vm_save_disk.vm->disk_busy && at+n<=vm_save_disk.size);
    memcpy(out,vm_save_disk.bytes+at,n); return 0;
}
static int vm_save_write(void *arg,uint32_t at,const void *in,unsigned n)
{
    (void)arg; CHECK(vm_save_disk.vm->disk_busy && at+n<=sizeof(vm_save_disk.bytes));
    memcpy(vm_save_disk.bytes+at,in,n); if (vm_save_disk.size<at+n) vm_save_disk.size=at+n; return 0;
}
static int vm_save_flush(void *arg) { (void)arg; CHECK(vm_save_disk.vm->disk_busy); return 0; }
static int vm_save_resize(void *arg,uint32_t n) { (void)arg; CHECK(vm_save_disk.vm->disk_busy && n<=vm_save_disk.size); vm_save_disk.size=n; return 0; }
static int vm_save_append(struct dos_save *s,uint32_t at,unsigned n,
                           void (*read_data)(void *,uint32_t,void *,unsigned),void *arg) {
    for (unsigned pos=0;pos<n;pos+=512) {
        uint8_t bytes[512]; read_data(arg,pos,bytes,512);
        int e=s->io.write(s->io.arg,at+pos,bytes,512); if (e) return e;
    }
    return 0;
}
static void vm_save_attach(struct dosvm *v)
{
    vm_save_disk.vm=v; v->persistent=true; v->game=1; v->save_file.writable=true;
    v->save=(struct dos_save){.alloc=save_index_alloc,.release=save_index_release,.memory=v,.quota=8192};
    struct dos_save_io io={vm_save_read,vm_save_write,vm_save_flush,vm_save_resize,0};
    struct dos_save_identity id={.game=1,.kernel=2}; memset(id.base,'a',64);
    disk_gate_take(v); CHECK(!dos_save_open(&v->save,&io,&id,vm_save_disk.size)); disk_gate_drop(v);
    v->sector_count=v->save.rows;
    for (unsigned i=0;i<v->read_capacity;i++) v->read_cache[i].count=0;
}
static void test_persistent_provider(void)
{
    empty(); memset(&vm_save_disk,0,sizeof(vm_save_disk));
    uint8_t first[512],second[512],got[512]; memset(first,0x64,512); memset(second,0x65,512);
    struct dosvm *v=create(); unsigned resident=v->info.resident;
    vm_save_attach(v); CHECK(!dosvm_disk_read(v,77,got) && memcmp(first,got,512));
    CHECK(!dosvm_disk_write(v,77,first) && !dosvm_disk_read(v,77,got) && !memcmp(first,got,512));
    CHECK(v->info.resident==resident+PAGE_SIZE && v->sector_count==1);
    struct dosvm_ledger ledger; dosvm_snapshot(&ledger);
    CHECK(ledger.overlay_rows==1 && v->save.index_pages==1 && ledger.pages==vm_owned_pages(v));
    unsigned owners[MM_OWNERS],pages; owners_count(owners,&pages);
    CHECK(ledger.pages==pages && owners[MM_VM_PRIVATE]>=v->read_pages+v->save.index_pages);
    struct blkdev dev; dosvm_disk_provider_init(v,&dev);
    uint32_t point=v->save.committed; CHECK(!dev.flush(&dev) && v->save.committed==point && v->save.pending);
    CHECK(!dosvm_disk_flush(v));
    uint32_t committed=v->save.committed;
    CHECK(!dosvm_disk_write(v,77,second)); v->save_discarding=true;
    CHECK(!dev.flush(&dev) && v->save.committed==committed && v->save.pending==1);
    destroy(v,true); CHECK(v->info.data_loss); empty();
    v=create(); vm_save_attach(v);
    CHECK(v->save.recovered_bytes==1024 && !dosvm_disk_read(v,77,got) && !memcmp(first,got,512));
    CHECK(!dosvm_disk_write(v,77,second)); destroy(v,false); empty();
    v=create(); vm_save_attach(v); CHECK(v->save.sealed);
    CHECK(!dosvm_disk_read(v,77,got) && !memcmp(second,got,512));
    unsigned writes=0; int e;
    while (!(e=dosvm_disk_write(v,78,first))) writes++;
    CHECK(writes && e==-FS_ENOSPC && v->save.full && !v->save.readonly && !v->save.failed);
    uint32_t end=v->save.end;
    CHECK(dosvm_disk_write(v,79,first)==-FS_ENOSPC && v->save.end==end);
    CHECK(!dosvm_disk_read(v,77,got) && !memcmp(second,got,512));
    destroy(v,false); CHECK(v->save.sealed && v->save.full && !v->info.data_loss); empty();
    puts("PASS persistent VM provider: cache merge/invalidation, committed restart, forced rollback, quota/full/seal, private index pages and zero teardown ledger");
}
/* The FAT adapter is separately qualified against real VFS below; here the
 * monitor harness replaces only that boundary, checking selection/lifetime. */
static unsigned lazy_file_flushes;
static int lazy_file_error;
static bool lazy_file_hold_gate;
static struct dos_file_volume lazy_volume;
int dosvm_file_flush(struct dosvm *v)
{
    CHECK(v->file_volume && v->save_lazy_busy && !v->disk_busy);
    lazy_file_flushes++;
    if (lazy_file_error) return lazy_file_error;
    int e=provider_commit(v);
    if (lazy_file_hold_gate) v->disk_busy=true;
    return e;
}
static bool lazy_cancelled;
static bool lazy_cancel(void *arg) { (void)arg; return lazy_cancelled; }
static void test_lazy_diagnostic_contention(void)
{
    empty(); memset(&vm_save_disk,0,sizeof(vm_save_disk));
    struct dosvm *v=create(); vm_save_attach(v); v->started=true;
    struct vfs_request r={.now=provider_test_clock,.pause=provider_test_pause,.cancelled=lazy_cancel};
    /* Production capacity assistance enters poll_one synchronously with the
     * provider gate held by another task. Neither diagnostic may join it. */
    for (unsigned cancelled=0;cancelled<2;cancelled++) {
        v->save.buffering=true; v->save.pending=3072; v->disk_busy=true;
        v->save_lazy_next=g_ticks; r.deadline=provider_test_clock(0)+DOS_STORAGE_BUDGET_US;
        lazy_cancelled=cancelled; host_storage_request=&r;
        CHECK(dosvm_disk_write_ready(v)==(cancelled ? -VFS_ECANCELLED : -VFS_ETIMEOUT));
        CHECK(v->disk_busy && !v->save_lazy_busy);
        if (!cancelled) CHECK(provider_test_clock(0)==r.deadline);
        v->disk_busy=false; v->save.pending=0; v->save.buffering=false;
    }
    /* A cancelled request that reaches the worker also skips diagnostics. */
    v->disk_busy=true; v->save_lazy_next=g_ticks;
    dosvm_disk_poll_one(v); CHECK(!v->save_lazy_busy && v->disk_busy);
    v->disk_busy=false;
    host_storage_request=0; lazy_cancelled=false;
    /* Contention arising after flush must skip the second sample too. */
    uint8_t sector[512]={1}; CHECK(!dosvm_disk_write(v,71,sector));
    v->file_volume=&lazy_volume; lazy_file_hold_gate=true;
    g_ticks+=1000; v->save_lazy_next=g_ticks;
    dosvm_disk_poll_one(v);
    CHECK(v->disk_busy && !v->save_lazy_busy && !v->save.pending);
    v->disk_busy=false; lazy_file_hold_gate=false; v->file_volume=0;
    destroy(v,false); empty();
    puts("PASS lazy diagnostics: occupied gate preserves timeout/cancellation and skips post-flush sampling");
}
static uint64_t lazy_boundary_now,lazy_boundary_step;
static unsigned lazy_boundary_pauses;
static uint64_t lazy_boundary_clock(void *arg) { (void)arg; return lazy_boundary_now; }
static void lazy_boundary_pause(void *arg)
{
    (void)arg; lazy_boundary_now+=lazy_boundary_step; lazy_boundary_pauses++;
    lazy_cancelled=true;
}
static void test_capacity_cancellation_boundaries(void)
{
    empty(); memset(&vm_save_disk,0,sizeof(vm_save_disk));
    struct dosvm *v=create(); vm_save_attach(v);
    /* Keep the lazy worker occupied so the real capacity helper parks.
     * Cancellation and both local limits become due in the same pause. */
    const uint64_t limits[]={DOS_FILE_WRITE_BUDGET_US,DOS_FILE_WRITE_LIMIT_US};
    for (unsigned i=0;i<ARRAY_SIZE(limits);i++) {
        struct vfs_request r={.deadline=limits[i],.now=lazy_boundary_clock,
            .pause=lazy_boundary_pause,.cancelled=lazy_cancel};
        for (unsigned shared=0;shared<2;shared++) {
            r.deadline=shared ? limits[i] : limits[i]+1;
            lazy_boundary_now=0; lazy_boundary_step=limits[i]; lazy_boundary_pauses=0; lazy_cancelled=false;
            v->save_lazy_busy=true; v->save.buffering=true; v->save.pending=3072;
            host_storage_request=&r;
            CHECK(dosvm_disk_write_ready(v)==-VFS_ECANCELLED && lazy_boundary_pauses==1);
            CHECK(lazy_boundary_now==limits[i] && v->save_lazy_busy);
        }
    }
    host_storage_request=0; lazy_cancelled=false;
    v->save_lazy_busy=false; v->save.pending=0; v->save.buffering=false;
    destroy(v,false); empty();
    puts("PASS capacity cancellation: 30 s and hard-limit boundaries, with and without shared expiry");
}
static void test_clean_idle_contention(void)
{
    empty(); memset(&vm_save_disk,0,sizeof(vm_save_disk));
    struct dosvm *v=create(); vm_save_attach(v); v->started=true; v->file_volume=&lazy_volume;
    /* An unrelated writer holds the private FAT turn, with no dirty work.
     * The flush fixture fails if invoked: idle sampling must not queue. */
    lazy_volume.space.turn_owner[2]=1; lazy_volume.space.turn_depth[2]=1;
    unsigned flushed=lazy_file_flushes;
    lazy_file_error=-FS_EIO; v->save_lazy_next=g_ticks; v->save_lazy_notified=true;
    uint64_t begin=g_ticks; dosvm_disk_poll_one(v);
    CHECK(lazy_file_flushes==flushed && !v->save_lazy_busy && !v->save_lazy_notified);
    CHECK(g_ticks==begin && !v->save_flush_debt && !v->info.data_loss);
    lazy_volume.space.turn_owner[2]=0; lazy_volume.space.turn_depth[2]=0; lazy_file_error=0;
    /* Even an empty journal cannot suppress publication/mirror repair or
     * failed-flush retry. The real FAT repair matrix runs in persistent saves. */
    for (unsigned i=0;i<3;i++) {
        lazy_volume.fat.publication_pending=i==0; lazy_volume.fat.mirror_pending=i==1;
        v->save_flush_debt=i==2; v->save_lazy_next=g_ticks;
        dosvm_disk_poll_one(v); CHECK(lazy_file_flushes==++flushed && !v->save_lazy_busy);
    }
    lazy_volume.fat.publication_pending=false; lazy_volume.fat.mirror_pending=false;
    v->file_volume=0; destroy(v,false); empty();
    puts("PASS clean idle: occupied writer turn skipped; publication, mirror and retry work retained");
}
static void test_lazy_provider(void)
{
    test_lazy_diagnostic_contention();
    test_capacity_cancellation_boundaries(); test_clean_idle_contention();
    empty(); memset(&vm_save_disk,0,sizeof(vm_save_disk));
    struct dosvm *v=create(); vm_save_attach(v);
    v->started=true; v->save_lazy_next=g_ticks+DOSVM_SAVE_INTERVAL_MS;
    uint8_t first[512],last[512],got[512]; memset(first,0x42,512); memset(last,0x43,512);
    uint32_t frontier=v->save.committed;
    for (unsigned i=0;i<4;i++) CHECK(!dosvm_disk_write(v,70+i,first));
    g_ticks=v->save_lazy_next-1; dosvm_disk_poll();
    CHECK(v->save.committed==frontier && v->save.pending==4);
    g_ticks++;
    bool view=dosvm_disk_view_enter(v); dosvm_disk_poll();
    CHECK(v->save.committed==frontier && v->save.pending==4 && !v->save_lazy_busy);
    bool nested=dosvm_disk_view_enter(v); dosvm_disk_view_leave(v,nested); CHECK(v->save_view_busy);
    dosvm_disk_view_leave(v,view); CHECK(!v->save_view_busy); dosvm_disk_poll();
    CHECK(v->save.committed==frontier+4*1024+512 && !v->save.pending && !v->save.sealed);
    CHECK(!dosvm_disk_write(v,70,last));
    g_ticks=v->save_lazy_next-1; dosvm_disk_poll();
    destroy(v,true); CHECK(v->info.data_loss); empty();
    v=create(); vm_save_attach(v);
    CHECK(v->save.recovered_bytes==1024 && !dosvm_disk_read(v,70,got) && !memcmp(got,first,512));
    CHECK(!dosvm_disk_read(v,73,got) && !memcmp(got,first,512));
    /* A native mount must be flushed before the journal provider; the
     * callback runs pinned and outside the provider's disk gate. */
    v->started=true; v->save_lazy_next=g_ticks; v->file_volume=&lazy_volume;
    unsigned flushed=lazy_file_flushes;
    CHECK(!dosvm_disk_write(v,70,last)); dosvm_disk_poll();
    CHECK(lazy_file_flushes==flushed+1 && !v->save.pending && !v->save_lazy_busy);
    v->file_volume=0; destroy(v,true); CHECK(!v->info.data_loss); empty();
    v=create(); vm_save_attach(v);
    CHECK(!dosvm_disk_read(v,70,got) && !memcmp(got,last,512));
    /* In-flight lazy I/O retains the VM on a bounded destroy timeout. */
    v->save_lazy_busy=true;
    CHECK(dosvm_destroy(v->info.key,true)==-EBUSY && v->overlay_open && v->as.pd_phys);
    v->save_lazy_busy=false; destroy(v,false); empty();
    /* No journal I/O was admitted: the dirty frontier is a retry debt,
     * not confirmed loss. A later successful flush clears just that debt. */
    memset(&vm_save_disk,0,sizeof(vm_save_disk));
    v=create(); vm_save_attach(v); v->started=true; v->file_volume=&lazy_volume;
    CHECK(!dosvm_disk_write(v,71,first)); frontier=v->save.committed;
    lazy_file_error=-VFS_ETIMEOUT; v->save_lazy_next=g_ticks; dosvm_disk_poll();
    CHECK(v->save_flush_debt && !v->info.data_loss && v->save.committed==frontier && v->save.pending);
    lazy_file_error=0; g_ticks=v->save_lazy_next; dosvm_disk_poll();
    CHECK(!v->save_flush_debt && !v->info.data_loss && !v->save.pending && v->save.committed>frontier);
    /* A real device failure still reports loss, and later success cannot
     * erase already confirmed failure history. */
    CHECK(!dosvm_disk_write(v,71,last));
    lazy_file_error=-FS_EIO; g_ticks=v->save_lazy_next; dosvm_disk_poll();
    CHECK(v->save_flush_debt && v->info.data_loss);
    lazy_file_error=0; g_ticks=v->save_lazy_next; dosvm_disk_poll();
    CHECK(!v->save_flush_debt && v->info.data_loss);
    v->file_volume=0; destroy(v,false); empty();
    /* Production write-behind uses the same VM-private page allocator and
     * charges every buffer/head/LBA page against the existing commitment. */
    memset(&vm_save_disk,0,sizeof(vm_save_disk)); v=create(); vm_save_attach(v);
    v->save.append=vm_save_append; dos_save_buffer_enable(&v->save);
    unsigned resident=v->info.resident; frontier=v->save.committed;
    v->started=true;
    CHECK(!dosvm_disk_write(v,71,first)); uint64_t first_due=v->save_lazy_next;
    g_ticks+=500; CHECK(!dosvm_disk_write(v,71,last));
    CHECK(v->save.pending==1 && v->save.rows==1 && v->save.buffer_pages==3 && v->save_lazy_next==first_due+500);
    CHECK(!dosvm_disk_read(v,71,got) && !memcmp(got,last,512));
    struct dosvm_ledger ledger; dosvm_snapshot(&ledger); CHECK(ledger.pages==vm_owned_pages(v));
    g_ticks=v->save_lazy_next-1; dosvm_disk_poll(); CHECK(v->save.committed==frontier);
    g_ticks++; dosvm_disk_poll();
    CHECK(!v->save.pending && !v->save.buffer_pages && v->info.resident==resident+PAGE_SIZE);
    CHECK(v->save.committed==frontier+1024+512 && !dosvm_disk_read(v,71,got) && !memcmp(got,last,512));
    CHECK(!dosvm_disk_write(v,71,first)); v->save_discarding=true;
    destroy(v,false); CHECK(v->info.data_loss); empty();
    v=create(); vm_save_attach(v);
    CHECK(!dosvm_disk_read(v,71,got) && !memcmp(got,last,512)); destroy(v,false); empty();
    puts("PASS failed activation: unpublished buffered tail discarded even on orderly close; older committed view survives");
    /* PIT wakes the supervisor; a new write postpones the idle deadline
     * before that supervisor runs. Its consumed notification must rearm. */
    memset(&vm_save_disk,0,sizeof(vm_save_disk)); v=create(); vm_save_attach(v);
    v->save.append=vm_save_append; dos_save_buffer_enable(&v->save); v->started=true;
    CHECK(!dosvm_disk_write(v,71,first));
    g_ticks=v->save_lazy_next; unsigned wakes=lazy_notifications;
    dosvm_tick(); CHECK(v->save_lazy_notified && lazy_notifications==wakes+1);
    CHECK(!dosvm_disk_write(v,71,last)); dosvm_disk_poll();
    CHECK(!v->save_lazy_notified && v->save.pending==1);
    g_ticks=v->save_lazy_next; dosvm_tick();
    CHECK(v->save_lazy_notified && lazy_notifications==wakes+2);
    dosvm_disk_poll(); CHECK(!v->save.pending && !v->save_lazy_notified);
    destroy(v,false); empty();
    puts("PASS lazy notification race: consumed postponed wake rearms PIT, next deadline drains open journal");
    puts("PASS buffered VM provider: coalesced sector, 3 s after last write, charged buffer pages, lazy release, committed read and zero teardown ledger");
    puts("PASS lazy DOS durability: 3 s deadline, coalesced frontier, forced-end delay bound, FAT-first pin, committed reopen, teardown retention");
}
