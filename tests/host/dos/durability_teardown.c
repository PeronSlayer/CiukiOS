/* Production teardown from dosvm_destroy through DFV2 and the disk seal.
 * Only scheduler, display, peripherals and PMM are host seams. The runner
 * extracts the unmodified lifecycle functions from dosvm.c at build time.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "durability_cpu_shim.h"
#include <assert.h>
#include <ciuki/kernel.h>
#include "../../../src/kernel/vm/dos_file_vm.c"
struct dosvm *durability_provider_vm(void);
static struct unified_runtime *teardown_runtime;
static unsigned teardown_freed;
static struct task teardown_caller;
struct task *g_current=&teardown_caller;
static bool destroying[DOSVM_LIMIT];
static struct dosvm_key input_focus;
static int fullscreen_pin_wait(const struct dosvm *v) { (void)v; return 0; }
static int fullscreen_release(const struct dosvm *v,struct dosvm_key key) { (void)v; (void)key; return 0; }
static void pool_unpin(struct dosvm *v) { (void)v; assert(0); }
void dosvm_uart_close(struct dosvm *v) { (void)v; }
int dosvm_network_detach(struct dosvm *v) { (void)v; return 0; }
void dosvm_netbios_detach(struct dosvm *) __attribute__((weak)); /* fx-bc-nw3: optional in the kernel (dosvm.c #pragma weak) */
void dosvm_audio_close(struct dosvm *v) { (void)v; }
int dosvm_floppy_close(struct dosvm *v) { (void)v; return 0; }
void dosvm_perf_dump(struct dosvm *v) { (void)v; }
/* fx-u13integ2 / fx-stuckfire: this storage fixture injects no input.
 * Keep the new telemetry lifecycle at the peripheral seam, asserting that
 * it cannot hide queued keys or held buttons. */
void dosvm_input_audit_end(struct dosvm *v)
{
    assert(v==durability_provider_vm() && !v->kbd.count && !v->kbd.ahead_count && !v->mouse.buttons);
    v->input_audit.ended=true;
}
void dosvm_input_audit_report(struct dosvm *v)
{
    dosvm_input_audit_end(v);
    v->input_audit.reported=true;
}
void dosvm_present_notify(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_stopping(struct dosvm *v) { (void)v; }
bool dosvm_fullscreen_pinned(const struct dosvm *v) { (void)v; return false; }
void dosvm_vga_sync(struct dosvm *v,bool loading) { (void)v; (void)loading; }
void dosvm_memory_close(struct dosvm *v) { (void)v; assert(0); }
void dpmi_close(struct dosvm *v) { (void)v; assert(0); }
void as_destroy(struct aspace *as) { (void)as; assert(0); }
bool task_alive(const struct task *task) { (void)task; assert(0); return false; }
void task_reap(struct task *task) { (void)task; assert(0); }
void task_kill(struct task *task,int code) { (void)task; (void)code; assert(0); }
bool deadline_passed(uint64_t until) { return g_ticks>=until; }
bool rec_active(void) { return false; }
void rec_emit(const char *probe,const char *event,const char *format,...) { (void)probe; (void)event; (void)format; assert(0); }
void dosvm_file_trace_close(struct dosvm *v,unsigned pending) { (void)v; (void)pending; }
extern void audio_vm_detach(struct dosvm_key) __attribute__((weak));
#pragma weak dosvm_print_flush
#pragma weak dosvm_game_ports_close
#pragma weak dosvm_lpt_stop
struct dosvm *dosvm_lookup(struct dosvm_key key) {
    struct dosvm *v=durability_provider_vm();
    return key.id==v->info.key.id && key.generation==v->info.key.generation ? v : 0;
}
#include "durability_destroy.inc"
bool durability_teardown_free(uint32_t phys) {
    if (!teardown_runtime || phys!=0x10000000u+teardown_freed*PAGE_SIZE) return false;
    teardown_freed++;
    if (teardown_freed==(sizeof(*teardown_runtime)+PAGE_SIZE-1)/PAGE_SIZE) {
        free(teardown_runtime); teardown_runtime=0;
    }
    return true;
}
static uint64_t teardown_wall(void *arg) { (void)arg; return g_ticks*1000u; }
static bool teardown_cancelled(void *arg) { return ((struct dosvm *)arg)->info.state==DOSVM_STOPPING; }
static void teardown_pause(void *arg) { (void)arg; g_ticks++; }
struct dos_file_volume *durability_teardown_volume(void) {
    assert(!teardown_runtime);
    struct dosvm *v=durability_provider_vm();
    teardown_runtime=calloc(1,sizeof(*teardown_runtime)); assert(teardown_runtime);
    teardown_freed=0;
    struct unified_runtime *r=teardown_runtime;
    v->unified=&r->unified; v->unified_phys=0x10000000u;
    v->unified_bytes=(sizeof(*r)+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    v->info.key.id=1; v->info.state=DOSVM_RUNNABLE;
    v->info.resident=v->info.commitment=v->unified_bytes;
    v->identity.system=true;
    struct dfv2_ifs_host host={.unmount=unified_unmount,.arg=v};
    struct dos_file_ops ops={0}; struct dfv2_backend backend;
    dfv2_ifs_init(&r->ifs,&r->unified,&ops,&host,1,v->info.key.generation);
    dfv2_ifs_backend(&r->ifs,&backend);
    dos_unified_init(&r->unified,v->info.key.generation,&ops,&backend);
    return &r->volume;
}
void durability_teardown_handle(int h) {
    struct unified_runtime *r=teardown_runtime;
    assert(r && r->volume.mounted);
    assert(!dfv2_ifs_map(&r->ifs,2,&r->volume.table,2,false));
    r->volume_open=true; r->ifs.mounted=r->ifs.active=true;
    r->ifs.owned=1u<<2;
    r->ifs.file[0]=(struct dfv2_ifs_file){.used=true,.guest=2,.handle=h,.table=&r->volume.table};
    r->ifs.request=(struct vfs_request){.arg=durability_provider_vm(),.now=teardown_wall,
        .deadline=g_ticks*1000u+30000000u,.cancelled=teardown_cancelled,.pause=teardown_pause};
    r->volume.table.request=&r->ifs.request;
}
int durability_teardown_destroy(bool forced) {
    return dosvm_destroy(durability_provider_vm()->info.key,forced);
}
bool durability_teardown_retained(int h) {
    struct dosvm *v=durability_provider_vm(); struct unified_runtime *r=teardown_runtime;
    return r && v->unified==&r->unified && !r->unified.dead && r->volume_open &&
        r->ifs.mounted && r->ifs.file[0].used && v->file_volume==&r->volume &&
        r->volume.mounted && r->volume.table_ready && r->volume.table.handles[h] &&
        v->info.commitment && !v->info.data_loss && !v->save_discarding && v->overlay_open;
}
bool durability_teardown_dead(void) {
    struct dosvm *v=durability_provider_vm();
    return !teardown_runtime && teardown_freed && !v->unified && !v->file_volume &&
        v->info.state==DOSVM_DEAD && !v->info.commitment && !v->info.cleanup_error && !v->info.data_loss;
}
