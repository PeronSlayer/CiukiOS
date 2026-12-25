/* Actual native mapping/entry adapter with modeled MMU and V86 trampoline.
 * No physical I/O, privileged instruction or original VxD executes here.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/mm.h>
#define CIUKI_KPAGES_H
static void *kpages_alloc_owner(size_t,enum mm_owner);
static void kpages_free_owner(void *,size_t,enum mm_owner);
#define CIUKI_CPU_H
static uint32_t flags;
static uint32_t irq_save(void) { uint32_t f=flags;flags=0;return f; }
static void irq_restore(uint32_t f) { flags=f; }
static void sti(void) { flags|=0x200; }
static void cli(void) { flags&=~0x200u; }
static uint8_t arena[0x120000],stack_page[4096];
static void *phys_pointer(uint32_t pa)
{ if(pa>=0x300000 && pa<0x301000) return stack_page+(pa-0x300000);assert(pa>=0x100000 && pa<0x220000);return arena+(pa-0x100000); }
#undef P2V
#define P2V(pa) phys_pointer((uint32_t)(pa))
#include "src/kernel/ndis/system_vm_native.c"
static struct ndis_native n;
static struct task t;
static struct ntimage image;
struct task *g_current=&t;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
static bool live=true,withdraw,halt;
static unsigned allocated,mappings,pins,denied,stopped,map_calls,fail_map;
static uint32_t fail_revoke;
static uint32_t esp0;
static jmp_buf escaped;
static struct { uint32_t va,pa,flags;bool live; } maps[600];
static void *kpages_alloc_owner(size_t bytes,enum mm_owner owner)
{ assert(owner==MM_NET);void *p=calloc(1,bytes);if(p) allocated++;return p; }
static void kpages_free_owner(void *p,size_t bytes,enum mm_owner owner)
{ assert(p && bytes && owner==MM_NET && allocated);allocated--;free(p); }
uint32_t ndis_net_resident_pages(void) { return physical?VM_BYTES/4096u:0; }
uint32_t pmm_alloc_contig(uint32_t pages) { assert(pages==VM_BYTES/4096u);memset(arena,0xa5,sizeof(arena));return 0x100000; }
void pmm_free(uint32_t pa) { assert(pa>=0x100000 && pa<0x100000+VM_BYTES); }
int mm_pin(struct mm_pin *p) { assert(p->generation==1);p->ticket=9;pins++;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t gen) { assert(p->ticket==9 && gen==1);pins--;p->ticket=0;return 0; }
int as_map_borrowed(struct aspace *as,uint32_t va,uint32_t pa,uint32_t permissions)
{
    assert(as==&t.as);if(++map_calls==fail_map) return -ENOMEM;
    for(unsigned i=0;i<600;i++) assert(!maps[i].live || maps[i].va!=va);
    for(unsigned i=0;i<600;i++) if(!maps[i].live) { maps[i].va=va;maps[i].pa=pa;maps[i].flags=permissions;maps[i].live=true;mappings++;return 0; }
    abort();
}
int as_revoke_borrowed(struct aspace *as,uint32_t va,uint32_t pa)
{
    assert(as==&t.as);
    if(fail_revoke && va==fail_revoke) return -EIO;
    for(unsigned i=0;i<600;i++) if(maps[i].live && maps[i].va==va) {
        assert(maps[i].pa==pa);maps[i].live=false;mappings--;return 0;
    }
    return -EFAULT;
}
uint32_t as_lookup(const struct aspace *as,uint32_t va,uint32_t *pte)
{
    assert(as==&t.as);
    if(va>=0x200000 && va<0x201000) return 0x300000+(va-0x200000);
    for(unsigned i=0;i<600;i++) if(maps[i].live && maps[i].va==(va&~4095u)) {
        if(pte) *pte=maps[i].flags;return maps[i].pa+(va&4095u);
    }
    return 0;
}
bool as_range_ok(const struct aspace *as,uint32_t at,uint32_t bytes,bool write)
{ (void)write;return bytes && at<=UINT32_MAX-bytes && as_lookup(as,at,NULL) && as_lookup(as,at+bytes-1,NULL); }
bool ndis_host_live(const struct ndis_user_host *h) { return h==&n.host && live; }
bool ntimage_executable(const struct ntimage *i,uint32_t at) { return i==&image && at==0x123456; }
int ndis_flags_resume(struct ndis_user_host *h,uint32_t at) { return h==&n.host && at==0x123456; }
uint64_t ndis_execution_now(void) { return g_ticks*1000u; }
void ndis_host_stop(struct ndis_user_host *h,const char *why,uint32_t vector,uint32_t eip,uint64_t now)
{ (void)vector;(void)eip;(void)now;assert(h==&n.host && !strcmp(why,"system-vm-reflection"));stopped++;live=false; }
void ndis_user_switch(const struct task *task) { ndis_system_vm_native_switch(task); }
void arch_io_install(const struct arch_io_range *ports,unsigned count) { assert(!ports && !count);denied++; }
void tss_set_kernel_stack(uint32_t at) { esp0=at; }
void arch_ldt_load_plain(const void *table,unsigned count) { assert(table==vm.ldt && count==NDIS_SYSVM_LDT_ENTRIES); }
void task_sleep_ms(uint32_t ms) { assert(ms==1);g_ticks++; }
void schedule(void) { g_need_resched=false; }
void fpu_handle_nm(void) { }
void klog(const char *fmt,...) { (void)fmt; }
void v86_leave(uint32_t continuation) { assert(continuation==0x1234);longjmp(escaped,1); }
void v86_enter(const struct v86_frame *input,uint32_t *continuation)
{
    assert(n.host.syscall_active && !(flags&0x200) && !n.system_vm->call.lease->revoked);
    *continuation=0x1234;ndis_system_vm_native_switch(&t);assert(esp0==0x1234);
    if(!setjmp(escaped)) {
        struct v86_frame f=*input;f.tf.vector=13;
        if(withdraw) ndis_vxd_backend_revoke(&n.system_vm->backend);
        if(halt) { f.tf.cs=0x8000;f.tf.eip=0;vm.low[0x80000]=0xf4; }
        f.tf.eax=0x9988;
        assert(ndis_system_vm_native_trap(&f.tf));abort();
    }
    sti(); /* the real v86_leave restores IF before returning to C */
}
static void initialize(void)
{
    n=(struct ndis_native){0};n.task=&t;n.host.native=&n;n.host.image=&image;
    n.memory.generation=n.host.generation=7;t.ndis_user_host=&n.host;t.kstack=(void *)0x300000;
    t.user=true;t.state=T_RUNNING;
    n.host.depth=1;n.host.active[0].deadline=1000000;n.host.active[0].token=1;
}
int main(void)
{
    for(unsigned fail=1;fail<=2u*NDIS_SYSVM_LOW_BYTES/4096u+3;fail++) {
        initialize();fail_map=fail;map_calls=0;assert(!ndis_system_vm_native_prepare(&n));
        assert(allocated==1 && pins==1);assert(ndis_system_vm_native_release(&n));assert(!allocated && !mappings);
    }
    fail_map=0;initialize();assert(ndis_system_vm_native_prepare(&n));
    assert(mappings==2u*NDIS_SYSVM_LOW_BYTES/4096u+3 && pins==1);
    assert(ndis_vxd_provider_available(n.memory.vxd_provider,1,0x44));
    assert(ndis_system_vm_native_target(&n.host,NDIS_SYSVM_CS32,0x2d*4));
    assert(!ndis_system_vm_native_target(&n.host,0x08,0) && !ndis_system_vm_native_target(&n.host,NDIS_SYSVM_CS32,1));
    /* No uninitialized control-page tail leaks out of the allocator. */
    for(unsigned i=sizeof(struct ndis_system_vm_control);i<4096;i++) assert(!arena[NDIS_SYSVM_LOW_BYTES+4096+i]);
    uint32_t handle=0,client=0;
    assert(n.memory.vxd_provider->vm_client(n.memory.vxd_provider->context,7,&handle,&client));
    assert(handle==VM_HANDLE && client==VM_CLIENT && vm.control->client_pointer==client && vm.client->cs==0xf000);
    memcpy(stack_page+0x800,(uint32_t[]){0x123456,0x1b,0x202},12);
    struct trap_frame tf={.vector=3,.cs=NDIS_SYSVM_CS16,.eip=0x2d*4+1,.user_ss=0x23,.user_esp=0x200800,.ds=0x23};
    assert(!ndis_system_vm_native_pm(&n.host,&tf)); /* no trusted transfer record */
    assert(ndis_system_vm_native_transfer(&n.host,NDIS_SYSVM_CS16,0x2d*4,4));
    assert(ndis_system_vm_native_pm(&n.host,&tf));
    assert(tf.cs==0x1b && tf.eip==0x123456 && tf.eax==0x9988 && tf.user_esp==0x20080c && n.host.virtual_if);
    assert(!n.system_vm->continuation && !n.host.syscall_active && !vm.running && !flags && !stopped && denied>=2);
    tf=(struct trap_frame){.vector=3,.cs=NDIS_SYSVM_CS32,.eip=0x2d*4+1,.user_ss=0x23,.user_esp=0x200800,.ds=0x23};
    assert(ndis_system_vm_native_transfer(&n.host,NDIS_SYSVM_CS32,0x2d*4,4));
    halt=true;n.host.active[0].deadline=5000;
    assert(ndis_system_vm_native_pm(&n.host,&tf) && stopped==1 && g_ticks==5 && !vm.running && !n.host.syscall_active);
    halt=false;live=true;n.host.active[0].deadline=1000000;
    /* Revoke while inside V86: unwind the real C continuation, no return to
     * a stopped host and no backing release before drain. */
    tf=(struct trap_frame){.vector=3,.cs=NDIS_SYSVM_CS32,.eip=0x2d*4+1,.user_ss=0x23,.user_esp=0x200800,.ds=0x23};
    assert(ndis_system_vm_native_transfer(&n.host,NDIS_SYSVM_CS32,0x2d*4,4));
    withdraw=true;assert(ndis_system_vm_native_pm(&n.host,&tf) && stopped==2 && !n.host.syscall_active && !vm.running);
    assert(ndis_vxd_backend_close(&n.system_vm->backend));n.memory.vxd_provider=NULL;
    assert(ndis_system_vm_native_release(&n) && !allocated && !mappings && pins==1);
    live=true;withdraw=false;initialize();assert(ndis_system_vm_native_prepare(&n));
    assert(ndis_vxd_backend_close(&n.system_vm->backend));n.memory.vxd_provider=NULL;
    fail_revoke=VM_LOW;assert(!ndis_system_vm_native_release(&n) && n.retained && allocated==1 && vm.published);
    assert(n.system_vm && pins==1 && mappings==NDIS_SYSVM_LOW_BYTES/4096u+3);
    fail_revoke=0;assert(ndis_system_vm_native_release(&n) && !allocated && !mappings && pins==1);
    (void)stack_page;puts("PASS native System VM mappings, sealed pages, CPL3 continuation model, LDT/IO/TSS switches and revoked unwind");
}
