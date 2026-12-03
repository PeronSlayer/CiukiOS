/* Native scheduler/trap adapter; all foreign code remains at CPL3.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "userhost_kernel.h"
#include "native.h"
#include "x87.h"
#include "system_vm_native.h"
#pragma weak ndis_system_vm_native_switch
#pragma weak ndis_system_vm_native_target
#pragma weak ndis_system_vm_native_pm
#include <ciuki/cpu.h>
#include <ciuki/kernel.h>
#include <ciuki/timing.h>
#include <ciuki/process.h>
#include <ciuki/signal.h>
static struct task *hosts[NDIS_HOST_MAX];
extern int copy_user(void *,const void *,uint32_t);
static uint64_t now_us(void)
{
    if(!g_cpu_tsc || !g_tsc_per_ms) return g_ticks*1000u;
    uint64_t cycles=read_tsc_serialized();
    return (cycles/g_tsc_per_ms)*1000u+(cycles%g_tsc_per_ms)*1000u/g_tsc_per_ms;
}
static bool user_resident(const struct task *t,uint32_t base,uint32_t bytes,bool write)
{
    if(!bytes || !as_range_ok(&t->as,base,bytes,write)) return false;
    for(uint32_t at=base&~4095u;at<(uint64_t)base+bytes;at+=4096) {
        uint32_t pte=0,phys=as_lookup(&t->as,at,&pte);
        if(!phys || !ledger_page_pinned(phys/4096) || (pte&(PTE_PCD|PTE_PWT))) return false;
    }
    return true;
}
int ndis_user_attach(struct task *t,struct ndis_user_host *h)
{
    /* Only the private native binding can attach a checked raw user host. */
    if(!ndis_user_host_available() || !t || !h || !t->user || t->as.memory ||
       proc_thread_for(t) || t->state!=T_BLOCKED || t->ndis_user_host ||
       !ndis_host_live(h) || !user_resident(t,h->dispatcher,1,false) || !h->stack_bytes) return 0;
    if(!h->native || &h->native->host!=h ||
       (h->native->nonpci?h->native->hardware!=&h->native->isa_hardware:
        h->native->hardware!=ndis_hardware_resources(h->image,&h->native->pci))) return 0;
    uint32_t dispatcher_pte=0;
    if(!as_lookup(&t->as,h->dispatcher,&dispatcher_pte) || (dispatcher_pte&PTE_W)) return 0;
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) {
        uint32_t top=h->dispatch_stack[i];
        if(top<h->stack_bytes || (top&15) ||
           !user_resident(t,top-h->stack_bytes,h->stack_bytes,true)) return 0;
        for(unsigned j=0;j<i;j++) if(top-h->stack_bytes<h->dispatch_stack[j] &&
            h->dispatch_stack[j]-h->stack_bytes<top) return 0;
    }
    uint32_t f=irq_save();
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(!hosts[i]) {
        hosts[i]=t; t->ndis_user_host=h; h->image->entered=true;
        irq_restore(f); return 1;
    }
    irq_restore(f); return 0;
}
/* fx-ndis round 24 (lead decision 3): the per-thread block FS selects while
 * a live host runs (process.c proc_task_switch; a host task has no
 * proc_thread, so no TEB of its own). */
uint32_t ndis_user_tib(const struct task *t)
{
    if(!t || !t->ndis_user_host || !ndis_host_live(t->ndis_user_host)) return 0;
    return t->ndis_user_host->tib;
}
/* Trap frame <-> the dispatcher's registers. */
static void seh_regs(const struct trap_frame *tf,struct ndis_seh_regs *r)
{ *r=(struct ndis_seh_regs){tf->eax,tf->ecx,tf->edx,tf->ebx,tf->user_esp,tf->ebp,tf->esi,tf->edi,tf->eip,tf->eflags}; }
static void seh_apply(struct trap_frame *tf,const struct ndis_seh_regs *r)
{
    tf->eax=r->eax;tf->ecx=r->ecx;tf->edx=r->edx;tf->ebx=r->ebx;tf->user_esp=r->esp;tf->ebp=r->ebp;
    tf->esi=r->esi;tf->edi=r->edi;tf->eip=r->eip;tf->eflags=r->eflags; /* ndis_user_return sanitises EFLAGS */
}
/* A trap no emulation took: dispatched to the driver's handlers when it is
 * one Windows dispatches in kernel mode and a callback runs; 1 handled. */
static int seh_trap(struct ndis_user_host *h,struct trap_frame *tf,uint32_t cr2,const uint8_t opcode[2])
{
    uint32_t code=0,params[2]={0,0};
    unsigned count=ndis_seh_code(tf->vector,tf->err,cr2,opcode,&code,params);
    if(!count || !ndis_host_live(h) || !h->tib || !h->depth) return 0;
    uint32_t high=h->dispatch_stack[h->depth-1],low=high-h->stack_bytes;
    struct ndis_seh_regs r;seh_regs(tf,&r);
    if(!ndis_seh_raise(&h->seh,&r,code,count-1u,params,low,high,(uint8_t)h->depth)) return 0;
    seh_apply(tf,&r);return 1;
}
void ndis_user_switch(const struct task *t)
{
    if(!t || !t->ndis_user_host) return; /* default deny/VGA installed by task.c */
    struct ndis_user_host *h=t->ndis_user_host;
    if(ndis_host_live(h)) arch_io_install(h->ports,h->port_count);
    else arch_io_install(0,0);
    if(ndis_system_vm_native_switch) ndis_system_vm_native_switch(t);
}
void ndis_user_task_stopping(struct task *t,int code)
{
    (void)code;
    if(!t || !t->ndis_user_host) return;
    struct ndis_user_host *h=t->ndis_user_host;
    ndis_host_stop(h,"host-exit",0,0,now_us());
    if(t==g_current) arch_io_install(0,0);
}
void ndis_user_reaped(struct task *t)
{
    if(!t || !t->ndis_user_host) return;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(hosts[i]==t) hosts[i]=0;
    /* Quarantine metadata and backing belong to kernel boot storage, not t. */
    t->ndis_user_host=0;
}
void ndis_user_timer(void)
{
    /* At most NETIF_MAX records, including blocked/yielded/queued hosts. This
     * is independent of the current task and of all driver/shim progress. */
    uint64_t now=now_us();
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(hosts[i]) {
        struct task *t=hosts[i]; struct ndis_user_host *h=t->ndis_user_host;
        if(h->orderly) continue; /* the worker owns the stopped address space until release */
        if(h->native) ndis_native_tick(h->native);
        ndis_host_watchdog(h,now);
        if(!ndis_host_live(h) && !h->syscall_active && t!=g_current && task_alive(t))
            task_kill(t,-1);
    }
    if(g_current && g_current->ndis_user_host && !ndis_host_live(g_current->ndis_user_host)) {
        arch_io_install(0,0); g_need_resched=true;
    }
}
void ndis_user_return(struct trap_frame *tf)
{
    if(!g_current || !g_current->ndis_user_host || (tf->cs&3)!=3) return;
    struct ndis_user_host *h=g_current->ndis_user_host;
    for(;;) {
        ndis_host_watchdog(h,now_us());
        if(h->init_retiring && ndis_host_live(h)) { g_current->state=T_BLOCKED;schedule();continue; }
        if(ndis_host_live(h) && !ndis_host_flags_valid(h))
            ndis_host_stop(h,"flag-site-changed",tf->vector,tf->eip,now_us());
        if(!ndis_host_live(h)) { arch_io_install(0,0); task_exit(-1); }
        if(ndis_system_vm_native_target && ndis_system_vm_native_target(h,(uint16_t)tf->cs,tf->eip)) break;
        if(h->nt) (void)ndis_nt_wait_resume(h->nt,tf);
        if(h->native) (void)ndis_native_fullmac_resume(h->native,tf);
        if(h->native) (void)ndis_mp_resume(&h->native->miniport,tf);
        if(!ndis_flags_resume(h,tf->eip)) {
            ndis_host_stop(h,"resume-code-preparation",tf->vector,tf->eip,now_us());continue;
        }
        if(ndis_host_deliver(h,tf,now_us())) break;
        if(h->depth && (!h->nt || !h->nt->wait[h->depth-1].active) &&
           (!h->native || (!h->native->miniport.call[h->depth-1].active && !ndis_native_fullmac_inline(h->native)))) break;
        /* Completion abandons the callback stack. No unbudgeted user spin
         * while idle: notification wakes this same parked continuation. */
        g_current->state=T_BLOCKED;
        schedule();
    }
    tf->eflags=(tf->eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
    if(h->tib) tf->fs=CIUKI_W32_FS_SELECTOR; /* round 24: FS names the host's NT_TIB */
}
static void user_call(struct ndis_user_host *h,struct trap_frame *tf)
{
    h->syscall_active=true;
    uint64_t now=now_us();
    switch(tf->eax) {
    case NDIS_USER_YIELD: tf->eax=0; g_need_resched=true; break;
    /* TAKE is reserved: callbacks are delivered only by the kernel return
     * hook, never admitted by an untrusted userspace scheduler. */
    case NDIS_USER_COMPLETE: {
        struct ndis_host_event event={0};
        if(h->depth) event=h->active[h->depth-1];
        uint32_t result=tf->esi;
        if(!ndis_host_return_event(h,tf,tf->ebx,tf->ecx,now))
            ndis_host_stop(h,"invalid-callback-completion",0,tf->eip,now);
        else if(h->native) ndis_native_callback_result(h->native,&event,result);
        break;
    }
    case NDIS_USER_REARM:
        if(h->native) ndis_host_stop(h,"unpaired-native-rearm",0,tf->eip,now);
        else tf->eax=ndis_host_rearm(h,tf->ebx,tf->ecx,now);
        break;
    case NDIS_USER_FLAGS: tf->eax=ndis_host_flags(h,tf->eflags); break;
    case NDIS_USER_RESTORE_FLAGS: tf->eax=ndis_host_restore_flags(h,tf->ebx); break;
    case NDIS_USER_DOORBELL:
        tf->eax=ndis_channel_doorbell(h->channel,tf->ebx);
        if(!tf->eax) ndis_host_stop(h,"invalid-packet-doorbell",0,tf->eip,now);
        break;
    case NDIS_USER_WAIT:
        /* Trap entry holds UP IRQ exclusion. Epoch check and parking share
         * that exclusion with producer publication: no check/sleep gap. */
        if(!h->channel || tf->ebx!=h->generation) {
            ndis_host_stop(h,"invalid-host-wait",0,tf->eip,now);break;
        }
        tf->eax=h->channel->epoch;
        if(!h->count && ndis_channel_wait(h->channel,tf->ebx,tf->ecx)) {
            g_current->state=T_BLOCKED;g_need_resched=true;
        }
        break;
    case NDIS_USER_TX_COMPLETE:
        tf->eax=ndis_channel_tx_complete(h->channel,tf->ebx,tf->ecx,tf->edx,(int)tf->esi);
        if(!tf->eax) ndis_host_stop(h,"invalid-packet-completion",0,tf->eip,now);
        break;
    case NDIS_USER_NT: {
        if(tf->ebx==NDIS_SEH_OPERATION) {                 /* round 24: a routine the SEH dispatch ran returned */
            struct ndis_seh_regs r;seh_regs(tf,&r);
            if(!ndis_seh_return(&h->seh,&r,tf->ecx)) ndis_host_stop(h,"host-exception-unhandled",0,tf->eip,now);
            else seh_apply(tf,&r);
            break;
        }
        uint64_t result=h->native?ndis_nt_service(&h->native->services,tf->ebx,tf->ecx):NDIS_NT_CANCELLED;
        /* Round 24: a callback loop calling into the driver on this stack. */
        if(ndis_nt_loop_operation(tf->ebx)) ndis_seh_loop(&h->seh,tf->ecx,(uint8_t)h->depth,(result>>32)!=0);
        tf->eax=(uint32_t)result;tf->edx=(uint32_t)(result>>32);
        if(h->nt) (void)ndis_nt_wait_park(h->nt,tf);
        break;
    }
    case NDIS_USER_NDIS:
        tf->eax=h->native?ndis_service(&h->native->ndis,tf->ebx,tf->ecx):NDIS_FAILURE;
        if(h->nt) (void)ndis_nt_wait_park(h->nt,tf);
        if(h->native) (void)ndis_native_fullmac_park(h->native,tf);
        if(h->native) (void)ndis_mp_park(&h->native->miniport,tf);
        break;
    default: ndis_host_stop(h,"unsupported-host-syscall",0,tf->eip,now); break;
    }
    h->syscall_active=false;
}
static int flag_read(void *ctx,uint32_t address,void *out,uint32_t bytes)
{
    struct task *t=ctx;
    return user_resident(t,address,bytes,false) && !copy_user(out,(const void *)(uintptr_t)address,bytes);
}
static int flag_write(void *ctx,uint32_t address,const void *in,uint32_t bytes)
{
    struct task *t=ctx;
    struct ndis_user_host *h=t->ndis_user_host;
    if(h && ndis_host_image_at(h,address)) return ndis_flags_store(h,address,in,bytes);
    return user_resident(t,address,bytes,true) && !copy_user((void *)(uintptr_t)address,in,bytes);
}
static int flag_probe_write(void *ctx,uint32_t address,uint32_t bytes)
{
    struct task *t=ctx;struct ndis_user_host *h=t->ndis_user_host;
    if(!h || !ndis_host_live(h) || !bytes || address>=0xc0000000u || bytes>0xc0000000u-address) return 0;
    while(bytes) {
        uint32_t take=bytes;const struct ntimage *d=ndis_host_image_at(h,address);
        if(d) {
            const struct pe_image *p=&d->pe;
            if(take>p->size-(address-p->base)) take=p->size-(address-p->base);
            if(!user_resident(t,address,take,false) || !ndis_flags_writable(h,address,take)) return 0;
        } else {                                      /* round 24: up to the next host image */
            for(uint32_t at=address+1;at-address<take;at=(at|4095u)+1u) if(ndis_host_image_at(h,at)) { take=at-address;break; }
            if(!user_resident(t,address,take,true)) return 0;
        }
        address+=take;bytes-=take;
    }
    return 1;
}
static int flag_input(void *ctx,uint16_t port,unsigned width,uint32_t *value)
{
    struct task *t=ctx;struct ndis_user_host *h=t->ndis_user_host;
    if(!h || !ndis_host_live(h) || !h->native || &h->native->host!=h ||
       (width!=1 && width!=2 && width!=4) || width>65536u-port || !value) return 0;
    struct ndis_nt_services *s=&h->native->services;
    if(!s->port) return 0;
    bool ok=false;uint32_t result=s->port(s->context,port,width,false,0,&ok);
    if(!ok) return 0;
    *value=result;return 1;
}
/* fx-ndis round 33: SLDT, STR, SGDT, SIDT and SMSW to a mediated page store
 * what the host thread would store natively at CPL3 (CR4.UMIP is never set
 * here, so CPL3 executes them): this CPU's registers, read in the host
 * task's own context. */
static int flag_system(void *ctx,unsigned which,bool operand16,uint8_t out[6])
{
    (void)ctx;
    if(read_cr4()&(1u<<11)) return 0;            /* CR4.UMIP: CPL3 would #GP */
    struct __attribute__((packed)) { uint16_t limit;uint32_t base; } table={0,0};
    uint16_t word=0;
    switch(which) {
    case 0:__asm__ volatile("sldt %0":"=m"(word));break;
    case 1:__asm__ volatile("str %0":"=m"(word));break;
    /* The instruction's own operand size (66 prefix): the CPU decides the
     * sixth byte as it would for the driver. */
    case 2:if(operand16) __asm__ volatile(".byte 0x66\n\tsgdt %0":"=m"(table));
           else __asm__ volatile("sgdt %0":"=m"(table));break;
    case 3:if(operand16) __asm__ volatile(".byte 0x66\n\tsidt %0":"=m"(table));
           else __asm__ volatile("sidt %0":"=m"(table));break;
    case 4:__asm__ volatile("smsw %0":"=m"(word));break;
    default:return 0;
    }
    if(which==2 || which==3) memcpy(out,&table,6);
    else { out[0]=(uint8_t)word;out[1]=(uint8_t)(word>>8); }
    return 1;
}
static int flag_x87(void *ctx,unsigned op,unsigned modrm,bool small,const struct trap_frame *tf,
                     uint32_t address,uint8_t state[108],uint8_t data[108])
{
    struct task *t=ctx;uint32_t eax,ebx,ecx,edx;
    cpuid(1,&eax,&ebx,&ecx,&edx);
    fpu_signal_export(t,state);
    uint32_t flags=irq_save(),cr0=read_cr0();clts();
    int r=ndis_x87_store(op,modrm,small,!!(ecx&1u),tf->eip,(uint16_t)tf->cs,address,(uint16_t)tf->ds,state,data);
    write_cr0(cr0);irq_restore(flags);return r;
}
static void flag_x87_commit(void *ctx,const uint8_t state[108]) { fpu_x87_import(ctx,state); }
bool ndis_user_trap(struct trap_frame *tf)
{
    if(!g_current || !g_current->ndis_user_host || (tf->cs&3)!=3 ||
       (tf->eflags&0x20000) || (tf->vector>=0x20 && tf->vector<0x30) || tf->vector==7) return false;
    struct ndis_user_host *h=g_current->ndis_user_host;
    if(ndis_system_vm_native_pm && ndis_system_vm_native_pm(h,tf)) {
        ndis_user_return(tf);if(g_need_resched) schedule();return true;
    }
    if(tf->vector==0x80 && ndis_host_live(h)) { ndis_host_retired(h,tf);user_call(h,tf); }
    else {
        uint8_t opcode=0,bytes[2]={0,0};uint32_t cr2=tf->vector==14?read_cr2():0;
        /* No pager/native signal handler. Raw host memory is resident and the
         * kernel copy fixup is the only allowed fault inside this read. */
        int emulated=0;
        if(tf->vector==1) emulated=ndis_host_debug(h,tf);
        if(tf->vector==14) {
            struct ndis_flag_access access={g_current,flag_read,flag_write,flag_probe_write,flag_input,flag_system,flag_x87,flag_x87_commit};
            emulated=ndis_flags_page_fault(h,tf,cr2,&access);
            if(emulated==3) { tf->vector=16;tf->err=0;cr2=0;emulated=0; }
        }
        if(tf->vector==3) {
            struct ndis_flag_access access={g_current,flag_read,flag_write,flag_probe_write,flag_input,flag_system,flag_x87,flag_x87_commit};
            emulated=ndis_flags_breakpoint(h,tf,&access);
        }
        if(tf->vector==13 && as_range_ok(&g_current->as,tf->eip,1,false) &&
           !copy_user(&opcode,(const void *)(uintptr_t)tf->eip,1))
            emulated=ndis_host_gp(h,tf,opcode);
        /* Round 24 (lead decision 3): a handled exception continues the
         * driver; an unhandled one, or one raised while a dispatch runs,
         * quarantines it as before. */
        if(!emulated && tf->vector==13 && as_range_ok(&g_current->as,tf->eip,2,false))
            (void)copy_user(bytes,(const void *)(uintptr_t)tf->eip,2);
        if(!emulated && h->seh.active) ndis_seh_reset(&h->seh);
        else if(!emulated) emulated=seh_trap(h,tf,cr2,bytes);
        if(!emulated) ndis_host_stop(h,"host-fault",tf->vector,tf->eip,now_us());
        if(emulated==2) g_need_resched=true;
    }
    ndis_user_return(tf); /* faults bypass recoverable native signals */
    if(g_need_resched) schedule();
    return true;
}
