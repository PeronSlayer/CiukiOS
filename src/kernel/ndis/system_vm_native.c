/* System VM legacy address space shared by native NDIS clients. The kernel
 * never runs foreign instructions. All entry uses the existing CPL3 V86
 * trampoline, with a separate extended frame and pinned continuation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "system_vm_native.h"
#include "native.h"
#include "pccard.h"
#include "execution.h"
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/cpu.h>
#define VM_HANDLE 0x71000000u
#define VM_CODE (VM_HANDLE+4096u)
#define VM_CLIENT (VM_HANDLE+8192u)
#define VM_LOW 0x71100000u
#define VM_BYTES (NDIS_SYSVM_LOW_BYTES+12288u)
static struct ndis_system_vm vm;
static uint32_t physical;
static struct mm_pin backing;
static bool creating,retained;
extern void v86_enter(const struct v86_frame *,uint32_t *);
extern void v86_leave(uint32_t) __attribute__((noreturn));
static uint32_t page_flags(uint32_t at)
{ return PTE_U|((at>=0xf0000u && at<0xf2000u)?0:PTE_W); }
static bool create(void)
{
    if(retained) return false;
    if(vm.published) return true;
    uint32_t f=irq_save();if(creating) { irq_restore(f);return false; }creating=true;irq_restore(f);
    if(ndis_net_resident_pages()+VM_BYTES/4096u>NDIS_NET_BUDGET_PAGES) goto failed;
    physical=pmm_alloc_contig(VM_BYTES/4096u);if(!physical) goto failed;
    mm_claim(physical,VM_BYTES/4096u,MM_NET);
    backing=(struct mm_pin){.first_pfn=physical/4096u,.pages=VM_BYTES/4096u,.generation=1,
        .address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_CPU};
    if(mm_pin(&backing)) goto failed;
    uint8_t *low=P2V(physical);memset(low,0,VM_BYTES);
    if(!ndis_system_vm_init(&vm,1,VM_HANDLE,VM_CODE,VM_LOW,low,low+NDIS_SYSVM_LOW_BYTES,
                           (void *)(low+NDIS_SYSVM_LOW_BYTES+4096u))) goto failed;
    vm.client=(void *)(low+NDIS_SYSVM_LOW_BYTES+8192u);vm.control->client_pointer=VM_CLIENT;
    struct v86_frame idle={.tf={.cs=0xf000,.eip=0x1000,.user_ss=0x9000,.user_esp=0xfff0,.eflags=V86_VM|V86_IF|2u}};
    v86_set_vif(&vm.monitor,true);ndis_system_vm_save_client(&vm,&idle);
    /* The mapped execution/return adapter below now exists. No backend has
     * acquired this owner while creation was incomplete. */
    vm.published=true;creating=false;return true;
failed:
    if(backing.ticket && mm_unpin(&backing,1)) { retained=true;creating=false;return false; }
    if(physical) for(uint32_t at=0;at<VM_BYTES;at+=4096) mm_free(physical+at,MM_NET);
    physical=0;memset(&vm,0,sizeof(vm));memset(&backing,0,sizeof(backing));creating=false;return false;
}
static int map_high(struct ndis_native *n,struct ndis_system_vm_native *s,bool install)
{
    for(uint32_t at=0;at<NDIS_SYSVM_LOW_BYTES;at+=4096) {
        uint32_t va=VM_LOW+at,pa=physical+at;
        if(install) {
            if(as_map_borrowed(&n->task->as,va,pa,page_flags(at))) {
                while(at) { at-=4096;if(as_revoke_borrowed(&n->task->as,VM_LOW+at,physical+at)) { n->retained=true;return 0; } }
                return 0;
            }
        } else if(as_revoke_borrowed(&n->task->as,va,pa)) { n->retained=true;return 0; }
    }
    s->high_mapped=install;return 1;
}
int ndis_system_vm_native_prepare(struct ndis_native *n)
{
    if(!n || !n->task || n->system_vm || !n->memory.generation || !create()) return 0;
    struct ndis_system_vm_native *s=kpages_alloc_owner(sizeof(*s),MM_NET);if(!s) return 0;
    memset(s,0,sizeof(*s));n->system_vm=s;
    if(!map_high(n,s,true)) goto failed;
    if(as_map_borrowed(&n->task->as,VM_CODE,physical+NDIS_SYSVM_LOW_BYTES,PTE_U)) goto failed;
    s->code_mapped=true;
    if(as_map_borrowed(&n->task->as,VM_HANDLE,physical+NDIS_SYSVM_LOW_BYTES+4096u,PTE_U)) goto failed;
    s->control_mapped=true;
    if(as_map_borrowed(&n->task->as,VM_CLIENT,physical+NDIS_SYSVM_LOW_BYTES+8192u,PTE_U|PTE_W)) goto failed;
    s->client_mapped=true;
    /* The low alias exists only in isolated raw NDIS address spaces. It is
     * not the firmware memory and contains no physical BIOS/device pages. */
    for(;s->mapped<NDIS_SYSVM_LOW_BYTES;s->mapped+=4096)
        if(as_map_borrowed(&n->task->as,s->mapped,physical+s->mapped,page_flags(s->mapped))) goto failed;
    struct ndis_vxd_vm_owner owner;
    if(!ndis_system_vm_owner(&vm,&s->lease,&owner)) goto failed;
    if(n->memory.vxd_provider) {
        /* installed.c acquired the socket first; its backend is still private
         * to this not-yet-loaded host. Do not copy/reacquire that lease. */
        if(!n->pccard || n->memory.vxd_provider!=&n->pccard->backend.provider ||
           !ndis_vxd_backend_add_vm(&n->pccard->backend,&owner)) goto failed;
    } else {
        if(!ndis_vxd_backend_open(&s->backend,n->memory.generation,&owner,NULL)) goto failed;
        n->memory.vxd_provider=&s->backend.provider;
    }
    return 1;
failed:
    /* The common native discard first revokes/drains the backend, then
     * removes these exact aliases. Do not free uncertain page-table state. */
    return 0;
}
int ndis_system_vm_native_release(struct ndis_native *n)
{
    if(!n || !n->system_vm) return 1;
    struct ndis_system_vm_native *s=n->system_vm;
    if(s->continuation || s->call.active || s->lease.active || s->lease.pinned || !n->task || retained) return 0;
    while(s->mapped) {
        uint32_t at=s->mapped-4096;
        if(as_revoke_borrowed(&n->task->as,at,physical+at)) { n->retained=true;return 0; }s->mapped=at;
    }
    if(s->high_mapped && !map_high(n,s,false)) return 0;
    if(s->code_mapped) {
        if(as_revoke_borrowed(&n->task->as,VM_CODE,physical+NDIS_SYSVM_LOW_BYTES)) { n->retained=true;return 0; }s->code_mapped=false;
    }
    if(s->control_mapped) {
        if(as_revoke_borrowed(&n->task->as,VM_HANDLE,physical+NDIS_SYSVM_LOW_BYTES+4096u)) { n->retained=true;return 0; }s->control_mapped=false;
    }
    if(s->client_mapped) {
        if(as_revoke_borrowed(&n->task->as,VM_CLIENT,physical+NDIS_SYSVM_LOW_BYTES+8192u)) { n->retained=true;return 0; }s->client_mapped=false;
    }
    kpages_free_owner(s,sizeof(*s),MM_NET);n->system_vm=NULL;return 1;
}
bool ndis_system_vm_native_target(const struct ndis_user_host *h,uint16_t sel,uint32_t off)
{
    if(!h || !h->native || !h->native->system_vm) return false;
    const struct ndis_system_vm_lease *l=&h->native->system_vm->lease;
    if(!l->vm || !l->pinned || l->revoked || l->host_generation!=h->generation || !vm.published || retained ||
       (sel!=NDIS_SYSVM_CS32 && sel!=NDIS_SYSVM_CS16) || off>1020u || (off&3u)) return false;
    uint32_t linear=0;
    return ndis_system_vm_address(&vm,sel,off,1,false,true,&linear,NULL) && linear>=VM_CODE &&
        linear-VM_CODE<NDIS_SYSVM_CODE_BYTES && vm.code[linear-VM_CODE]==0xcc;
}
static bool read_client(void *ctx,uint32_t at,void *out,unsigned bytes)
{
    const struct ndis_native *n=ctx;
    if(!as_range_ok(&n->task->as,at,bytes,false)) return false;
    uint8_t *p=out;
    while(bytes) {
        uint32_t pa=as_lookup(&n->task->as,at,NULL);unsigned size=4096u-(at&4095u);if(size>bytes) size=bytes;
        if(!pa) return false;memcpy(p,P2V(pa),size);p+=size;at+=size;bytes-=size;
    }
    return true;
}
bool ndis_system_vm_native_transfer(struct ndis_user_host *h,uint16_t selector,uint32_t offset,unsigned width)
{
    if(!ndis_system_vm_native_target(h,selector,offset) || (width!=2 && width!=4) ||
       !h->depth || h->depth>NDIS_HOST_DEPTH || !h->active[h->depth-1].token) return false;
    struct ndis_system_vm_native *s=h->native->system_vm;
    if(s->pending_width || s->call.active || s->continuation) return false;
    s->pending_selector=selector;s->pending_offset=offset;s->pending_width=(uint8_t)width;
    s->pending_token=h->active[h->depth-1].token;return true;
}
void ndis_system_vm_native_transfer_abort(struct ndis_user_host *h)
{
    if(h && h->native && h->native->system_vm) h->native->system_vm->pending_width=0;
}
static bool code_client(void *ctx,uint16_t sel,uint32_t off)
{
    struct ndis_native *n=ctx;
    return sel==0x1b && ntimage_executable(n->host.image,off) && ndis_flags_resume(&n->host,off);
}
void ndis_system_vm_native_switch(const struct task *t)
{
    if(!t || !t->ndis_user_host || !t->ndis_user_host->native || !t->ndis_user_host->native->system_vm) return;
    struct ndis_system_vm_native *s=t->ndis_user_host->native->system_vm;
    if(s->lease.pinned) arch_ldt_load_plain(vm.ldt,NDIS_SYSVM_LDT_ENTRIES);
    if(s->continuation) { arch_io_install(NULL,0);tss_set_kernel_stack(s->continuation); }
}
bool ndis_system_vm_native_pm(struct ndis_user_host *h,struct trap_frame *tf)
{
    if(!h || !h->native || !h->native->system_vm || tf->vector!=3 || !tf->eip ||
       !ndis_system_vm_native_target(h,(uint16_t)tf->cs,tf->eip-1u)) return false;
    struct ndis_native *n=h->native;struct ndis_system_vm_native *s=n->system_vm;
    if(h->syscall_active || s->call.active || s->continuation || g_current!=n->task || !n->task->user ||
       n->task->state!=T_RUNNING || !h->depth || h->depth>NDIS_HOST_DEPTH) return false;
    if(!s->pending_width || s->pending_selector!=tf->cs || s->pending_offset!=tf->eip-1u ||
       s->pending_token!=h->active[h->depth-1].token) return false;
    unsigned width=s->pending_width;s->pending_width=0;
    h->syscall_active=true;
    struct ndis_system_vm_access access={n,read_client,code_client};int result;
    for(;;) {
        if(!ndis_host_live(h) || !h->depth || h->depth>NDIS_HOST_DEPTH) { result=0;break; }
        uint64_t now=ndis_execution_now(),end=h->active[h->depth-1].deadline;
        uint64_t ms=end>now?(end-now)/1000u+((end-now)%1000u!=0):0;
        result=ms && ms<=UINT32_MAX?ndis_system_vm_enter(&s->lease,tf,&access,width,g_ticks,(uint32_t)ms,&s->call):0;
        if(result!=-EAGAIN || !ndis_host_live(h)) break;
        sti();task_sleep_ms(1);cli();
    }
    if(result==1) {
        arch_io_install(NULL,0);
        v86_prepare_return(&vm.monitor,&s->call.real);
        v86_enter(&s->call.real,&s->continuation); /* returns with IF set */
        cli();s->continuation=0;tss_set_kernel_stack((uint32_t)(uintptr_t)n->task->kstack+KSTACK_SIZE);
        if(ndis_host_live(h)) {
            result=ndis_system_vm_leave(&s->call,tf);
            if(result==1) h->virtual_if=s->call.result_if;
        }
        else { ndis_system_vm_cancel(&s->call);result=0; }
        ndis_user_switch(n->task);
    }
    h->syscall_active=false;
    if(result!=1) ndis_host_stop(h,"system-vm-reflection",tf->vector,tf->eip,ndis_execution_now());
    return true;
}
bool ndis_system_vm_native_trap(struct trap_frame *tf)
{
    if(!g_current || !g_current->ndis_user_host || !(tf->eflags&V86_VM)) return false;
    struct ndis_user_host *h=g_current->ndis_user_host;
    struct ndis_system_vm_native *s=h->native?h->native->system_vm:NULL;
    if(!s || !s->continuation || !s->call.active || vm.running!=&s->lease) return false;
    struct v86_frame *f=(void *)tf;int result=0;
    if(!ndis_host_live(h) || s->lease.revoked) result=v86_abort(&vm.monitor,f,-EINTR);
    else if((result=v86_check_deadline(&vm.monitor,g_ticks))==0) {
        if(tf->vector==13) result=v86_emulate(&vm.monitor,f);
        else if(tf->vector==1) result=v86_debug_step(&vm.monitor,f);
        else if(tf->vector==7) { fpu_handle_nm();return true; }
        else if(tf->vector<0x20) result=v86_abort(&vm.monitor,f,-EFAULT);
    }
    if(result==1 || result<0) {
        ndis_system_vm_save_client(&vm,f);
        s->call.real=*f;v86_leave(s->continuation);
    }
    while(result==2) {
        /* HLT sleeps until a deliverable virtual interrupt; it must not
         * execute its successor merely because another task ran. */
        sti();task_sleep_ms(1);cli();
        if(!ndis_host_live(h) || s->lease.revoked) result=v86_abort(&vm.monitor,f,-EINTR);
        else if((result=v86_check_deadline(&vm.monitor,g_ticks))==0) {
            int irq=v86_irq_deliver(&vm.monitor,f);
            result=irq<0?irq:vm.monitor.state==V86_HALTED?2:0;
        }
        if(result<0) { ndis_system_vm_save_client(&vm,f);s->call.real=*f;v86_leave(s->continuation); }
    }
    if(!result && v86_irq_deliver(&vm.monitor,f)<0) { s->call.real=*f;v86_leave(s->continuation); }
    ndis_system_vm_save_client(&vm,f);v86_prepare_return(&vm.monitor,f);
    if(g_need_resched) schedule();
    return true;
}
