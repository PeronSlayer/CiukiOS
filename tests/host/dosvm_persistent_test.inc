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
static struct dos_file_volume lazy_volume;
int dosvm_file_flush(struct dosvm *v)
{
    CHECK(v->file_volume && v->save_lazy_busy && !v->disk_busy);
    lazy_file_flushes++;
    if (lazy_file_error) return lazy_file_error;
    return provider_commit(v);
}
static void test_lazy_provider(void)
{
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
