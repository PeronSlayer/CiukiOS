/* Production dosvm_disk.c provider, with only CPU/memory/scheduler seams.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "durability_cpu_shim.h"
#include <ciuki/kernel.h>
#include "../../../src/kernel/vm/dosvm_internal.h"
#include "../../../src/kernel/vm/dos_file_volume.h"
#include <assert.h>
static struct dosvm vm;
volatile uint64_t g_ticks;
static struct blkdev provider;
static uint8_t *read_memory;
void *durability_phys(uint32_t phys) {
    assert(read_memory && phys && phys<=DOSVM_READ_BLOCKS);
    return read_memory+(phys-1u)*DOSVM_READ_SECTORS*512u;
}
void durability_provider_read_cache(void) {
    /* Same block count and refill/overlay merge as read_cache_open, with
     * admitted host RAM in place of physical-page accounting. */
    unsigned blocks=(vm.base_sectors+DOSVM_READ_SECTORS-1)/DOSVM_READ_SECTORS;
    if (blocks>DOSVM_READ_BLOCKS) blocks=DOSVM_READ_BLOCKS;
    read_memory=calloc(blocks,DOSVM_READ_SECTORS*512u); assert(read_memory);
    vm.read_capacity=blocks; vm.read_recent=0; vm.read_oldest=blocks-1;
    for (unsigned i=0;i<blocks;i++) {
        vm.read_cache[i].phys=i+1;
        vm.read_cache[i].previous=i ? i-1 : blocks;
        vm.read_cache[i].next=i+1;
    }
}
static bool supervisor_pending;
static unsigned supervisor_notifications,vm_tick_calls;
static pthread_mutex_t supervisor_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t supervisor_event=PTHREAD_COND_INITIALIZER;
static pthread_t supervisor_thread;
static bool supervisor_threaded,supervisor_stop,vm_parked;
static unsigned supervisor_runs,vm_pauses;
void proc_notify(void) {
    pthread_mutex_lock(&supervisor_lock);
    supervisor_pending=true; supervisor_notifications++;
    pthread_mutex_unlock(&supervisor_lock);
}
/* Deterministic single-CPU task handoff: the VM blocks in request.pause;
 * only a pending proc_notify permits the separate supervisor to run. No
 * VM/PIT tick, provider-pressure wake or unconditional poll drives it. */
static void *supervisor_main(void *arg) {
    (void)arg;
    pthread_mutex_lock(&supervisor_lock);
    for (;;) {
        while (!(vm_parked && supervisor_pending) && !supervisor_stop)
            pthread_cond_wait(&supervisor_event,&supervisor_lock);
        if (supervisor_stop) break;
        supervisor_pending=false;
        pthread_mutex_unlock(&supervisor_lock);
        dosvm_disk_poll_one(&vm);
        pthread_mutex_lock(&supervisor_lock);
        supervisor_runs++; vm_parked=false;
        pthread_cond_broadcast(&supervisor_event);
    }
    pthread_mutex_unlock(&supervisor_lock); return 0;
}
void durability_provider_supervisor_start(void) {
    assert(!supervisor_threaded && !supervisor_pending);
    supervisor_threaded=true; supervisor_stop=vm_parked=false;
    supervisor_runs=vm_pauses=0;
    assert(!pthread_create(&supervisor_thread,0,supervisor_main,0));
}
void durability_provider_pause(void) {
    pthread_mutex_lock(&supervisor_lock);
    assert(supervisor_threaded); vm_pauses++;
    if (supervisor_pending) {
        vm_parked=true; pthread_cond_broadcast(&supervisor_event);
        while (vm_parked) pthread_cond_wait(&supervisor_event,&supervisor_lock);
    }
    /* Advance wall time without delivering a VM or scheduler PIT tick. */
    g_ticks++;
    pthread_mutex_unlock(&supervisor_lock);
}
void durability_provider_supervisor_stop(void) {
    pthread_mutex_lock(&supervisor_lock);
    supervisor_stop=true; pthread_cond_broadcast(&supervisor_event);
    pthread_mutex_unlock(&supervisor_lock);
    assert(!pthread_join(supervisor_thread,0)); supervisor_threaded=false;
}
unsigned durability_provider_runs(void) { return supervisor_runs; }
unsigned durability_provider_pauses(void) { return vm_pauses; }
unsigned durability_provider_ticks(void) { return vm_tick_calls; }
bool durability_provider_gate_busy(void) { return vm.disk_busy; }
/* These are scheduler seams only: timer admission and supervisor work are
 * the same production functions called by dosvm_tick/dosvm_disk_poll. */
void durability_provider_tick(unsigned ms) {
    vm_tick_calls++;
    g_ticks+=ms; dosvm_disk_tick_one(&vm);
}
void durability_provider_poll(void) {
    assert(!supervisor_threaded);
    pthread_mutex_lock(&supervisor_lock);
    bool pending=supervisor_pending; supervisor_pending=false;
    pthread_mutex_unlock(&supervisor_lock);
    if (pending) dosvm_disk_poll_one(&vm);
}
unsigned durability_provider_notifications(void) { return supervisor_notifications; }
void durability_provider_due(void) {
    vm_tick_calls++;
    g_ticks=vm.save_lazy_next; dosvm_disk_tick_one(&vm);
}
/* Provider callbacks are entered on two host threads by the mirror test. */
static pthread_mutex_t irq_lock=PTHREAD_MUTEX_INITIALIZER;
uint32_t durability_irq_save(void) { pthread_mutex_lock(&irq_lock); return 0; }
void durability_irq_restore(uint32_t flags) { (void)flags; pthread_mutex_unlock(&irq_lock); }
void kwait_wake_all(struct kwait *wait) { (void)wait; }
bool kwait_wait_until(struct kwait *wait,bool (*ready)(void *),void *arg,uint64_t until)
{ (void)wait; (void)until; while (!ready(arg)) { struct timespec t={0,1000000}; nanosleep(&t,0); } return true; }
uint64_t deadline_after_ms(uint32_t ms) { return (uint64_t)fs_now_ms()+ms; }
void task_sleep_ms(uint32_t ms) { struct timespec t={ms/1000,(long)(ms%1000)*1000000}; nanosleep(&t,0); }
/* Weak: the saves test supplies a klog that counts readonly records. */
__attribute__((weak)) void klog(const char *fmt,...) { (void)fmt; }
__attribute__((weak)) void kpreempt_point(void) { }
/* No optional VM read cache is configured by this fixture. */
uint32_t pmm_alloc_contig(uint32_t pages) { (void)pages; assert(0); return 0; }
bool durability_teardown_free(uint32_t) __attribute__((weak));
void pmm_free(uint32_t phys) { assert(durability_teardown_free && durability_teardown_free(phys)); }
void *(kmalloc)(size_t bytes) { (void)bytes; assert(0); return 0; }
void kfree(void *p) { (void)p; assert(0); }
static int provider_base_read(void *ctx,uint32_t lba,uint32_t count,void *out) {
    (void)ctx; uint64_t position; size_t done=0;
    if (lba>=vm.base_sectors || count>vm.base_sectors-lba) return -FS_EINVAL;
    int e=vfs_seek(&vm.disk_table,vm.base,(int64_t)lba*512,VFS_SEEK_SET,&position);
    if (!e) e=vfs_read(&vm.disk_table,vm.base,out,(size_t)count*512u,&done);
    return e ? e : done==(size_t)count*512u ? 0 : -FS_EIO;
}
struct blkdev *durability_provider_open(struct vfs *outer,const struct dos_save_identity *id) {
    memset(&vm,0,sizeof(vm)); vm.info.key.generation=1;
    supervisor_pending=false; supervisor_notifications=vm_tick_calls=0;
    assert(!vfs_table_init(outer,&vm.disk_table,2));
    vm.base=vfs_open(&vm.disk_table,"C:\\BASE.IMG",VFS_READ,VFS_DENY_WRITE,0); assert(vm.base>=0);
    struct fat_entry entry; assert(!vfs_handle_stat(&vm.disk_table,vm.base,&entry,0));
    vm.base_open=true; vm.base_sectors=entry.size/512; vm.persistent=true;
    /* Distinguish stored sectors from the logical capacity: bases may omit
     * their unused zero tail. The recipe's partitioned layout (MBR, FAT16 at
     * LBA 63: UNIFIED.IMG and the H57 BASE.IMG) goes through the complete
     * production validator, as dosvm_disk_open_step does. The synthetic
     * superfloppies use non-16/63 CHS values that validator refuses; they go
     * through the production layout parser only. Before fx-relbeta2's fix
     * this fixture read its own superfloppy BPB at LBA 0 and aborted every
     * partitioned base (H57 pakread/space/notifications/progress/growing). */
    size_t done=0;
    assert(!vfs_read(&vm.disk_table,vm.base,vm.sector,512,&done) && done==512);
    if (fs_rd16(vm.sector+11)!=512) assert(!dosvm_disk_base_geometry(&vm));
    else {
        uint32_t start=0,total=0;
        assert(!dos_save_base_layout(provider_base_read,0,vm.base_sectors,vm.sector,&start,&total) && !start);
        vm.disk_sectors=total;
    }
    assert(vm.disk_sectors>=vm.base_sectors && vm.disk_sectors<=DOSVM_MAX_SECTORS);
    vm.save.sectors=dos_save_space(vm.disk_sectors); /* as dosvm_disk_open_step */
    vm.save_file=(struct dos_save_file){.table=&vm.disk_table};
    char path[DOS_SAVE_PATH]; unsigned archived=0;
    assert(!dos_save_store_open(&vm.save_file,&vm.save,id,DOS_SAVE_ROOT,path,&archived)); assert(!archived);
    vm.overlay=vm.save_file.fd; vm.table_ready=true;
    vm.overlay_open=true; dosvm_disk_provider_init(&vm,&provider); return &provider;
}
struct dos_save *durability_provider_save(void) { return &vm.save; }
void durability_provider_bind(struct dos_file_volume *volume) {
    dosvm_disk_bind_volume(&vm,volume); vm.file_volume=volume; vm.started=true;
}
__attribute__((weak)) int dosvm_file_flush(struct dosvm *v) { return dos_file_volume_flush(v->file_volume); }
struct dosvm *durability_provider_vm(void) { return &vm; }
void durability_provider_buffer(void) { dos_save_buffer_enable(&vm.save); }
int durability_provider_ready(void *arg) { (void)arg; return dosvm_disk_write_ready(&vm); }
uint32_t durability_provider_progress(void *arg,uint64_t *completed) { (void)arg; return dosvm_disk_write_progress(&vm,completed); }
void durability_provider_clock(uint64_t (*clock)(void *)) { vm.save_progress_clock=clock; }
int durability_provider_orderly_close(void) { return dosvm_disk_close(&vm,false); }
bool durability_provider_data_loss(void) { return vm.info.data_loss; }
bool durability_provider_owned(void) { return vm.overlay_open && vm.table_ready; }
void durability_provider_close(void) {
    free(read_memory); read_memory=0; vm.read_capacity=0;
    dos_save_release(&vm.save); vm.disk_table.request=0;
    if (vm.disk_table.vfs) vfs_table_destroy(&vm.disk_table);
    vm.base_open=vm.overlay_open=vm.table_ready=false;
}
