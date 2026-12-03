/* fx-ndis round 31 (lead decision 4): call 108 (CIUKI_SYS_NDIS_DEVICE), the
 * kernel binding of control_device.c: the installed NDIS hosts
 * (installed.c), the caller's privilege (administrators and SYSTEM, as call
 * 106), the user copies and the process-exit closes.
 *
 * fx-ndis round 32 (lead decision 2): the table's mutex is released while a
 * caller waits (a dispatch routine's return, a pended IRP, a file object's
 * lock), so other requests proceed; a pended IRP is waited for without a
 * time bound on a kwait the IRP's completion wakes (nt_services.c
 * irp_finish), and the wait ends when the caller's process stops or its
 * thread exits (the request is then cancelled as IoCancelThreadIo cancels
 * it). A kernel task ("ndis-ctldev") runs the background pass
 * (control_device.h ndis_control_service): cancels owed by exited threads
 * and processes, the 5-minute disassociation, CLEANUP and CLOSE of closed
 * file objects. Version 1 records (120 bytes) are served as before.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "control_device.h"
#include "installed.h"
#include "native.h"
#include "execution.h"
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/sync.h>
#include <ciuki/kmod.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
bool sysvc_admin(const struct security_subject *);
static struct kmutex lock = KMUTEX_CLASS("ndis.control", KMUTEX_LEVEL_OUTER);
static struct ndis_control table;
static struct kwait changed;                 /* waiters' predicates and the background's kick */
static struct task *background;
static volatile bool kicked;
static struct ndis_native *native_at(unsigned h)
{
    /* Called under IRQ exclusion. The returned services view is borrowed
     * under the table mutex or a kwait predicate's IRQ exclusion. An
     * unlocked routine_wait uses it only as a presence/generation test. */
    struct ndis_native *n=ndis_installed_native(h);
    return n && ndis_host_live(&n->host)?n:0;
}
static struct ndis_nt_services *services(void *c,unsigned h,uint32_t *generation)
{
    (void)c;uint32_t flags=irq_save();struct ndis_native *n=native_at(h);
    struct ndis_nt_services *s=NULL;
    if(n) { *generation=n->host.generation;s=&n->services; }
    irq_restore(flags);return s;
}
static int call(void *c,unsigned h,uint32_t routine,const uint32_t args[2],uint32_t *token)
{
    (void)c;struct ndis_native *n __attribute__((cleanup(ndis_installed_native_release)))=ndis_installed_native_acquire(h);
    return n && ndis_host_live(&n->host) && ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,2,args,ndis_execution_now(),token);
}
static int result(void *c,unsigned h,uint32_t token,uint32_t *status)
{
    (void)c;struct ndis_native *n __attribute__((cleanup(ndis_installed_native_release)))=ndis_installed_native_acquire(h);
    return n && ndis_host_live(&n->host) && ndis_native_take_result(n,n->host.generation,token,status);
}
static void poll(void *c,unsigned h)
{
    (void)c;struct ndis_native *n __attribute__((cleanup(ndis_installed_native_release)))=ndis_installed_native_acquire(h);
    if(n && ndis_host_live(&n->host)) ndis_native_poll(n);
}
static void stop(void *c,unsigned h,const char *why,uint32_t routine)
{
    (void)c;struct ndis_native *n __attribute__((cleanup(ndis_installed_native_release)))=ndis_installed_native_acquire(h);
    if(!n || !ndis_host_live(&n->host)) return;
    klog("[ndis] %s: control device request stopped the host (%s)",n->owner?n->owner:"ndis",why);
    ndis_host_stop(&n->host,why,0,routine,ndis_execution_now());
}
static uint64_t now(void *c) { (void)c;return ndis_execution_now(); }
static void nap(void *c) { (void)c;task_sleep_ms(1); }
static void unlock_table(void *c) { (void)c;kmutex_unlock(&lock); }
static void lock_table(void *c) { (void)c;kmutex_lock(&lock); }
/* The caller's thread is being torn down: its process stops, the thread
 * exits, or (fx-ndis round 33) it is terminated alone: Win32 TerminateThread
 * (win32/system.c W32_S_TERMINATE_THREAD) sets terminate_requested and
 * proc_interrupt makes the blocked task runnable, so the kwait below
 * re-evaluates this predicate at once and the wait ends without waiting for
 * the one-second re-check. Windows ends such a wait the same way: the
 * termination is queued as a special kernel APC (ReactOS 0.4.15 ps/kill.c
 * PspTerminateThreadByPointer), and KiInsertQueueApc (ke/apc.c) unwaits a
 * waiting target with STATUS_KERNEL_APC whatever its alertable flag; the
 * exiting thread's IRPs are then cancelled (IoCancelThreadIo): here
 * abandon() in control_device.c. A signal does not end the wait (a
 * synchronous, non-alertable I/O wait on Windows). */
static bool interrupted(void)
{
    struct proc_thread *t=proc_thread_for(g_current);
    return t && (t->process->state==PROC_STOPPING || t->exiting || (t->w32 && t->w32->terminate_requested));
}
struct waiting { bool (*ready)(void *);void *arg; };
static bool wait_ready(void *p) { struct waiting *w=p;return w->ready(w->arg) || interrupted(); }
static int wait(void *c,bool (*ready)(void *),void *arg,uint64_t due)
{
    (void)c;
    struct waiting w={ready,arg};
    for(;;) {
        if(interrupted()) return 0;
        if(ready(arg)) return 1;
        const uint64_t current=ndis_execution_now();
        if(due!=UINT64_MAX && current>=due) return 1;
        /* Woken by the completion; a one-second re-check covers a lost wake. */
        uint64_t ms=1000;
        if(due!=UINT64_MAX && (due-current)/1000u<ms) ms=(due-current)/1000u+1u;
        (void)kwait_wait_until(&changed,wait_ready,&w,deadline_after_ms((uint32_t)ms));
    }
}
static void wake(void *c) { (void)c;kwait_wake_all(&changed); }
static void kick(void *c) { (void)c;kicked=true;kwait_wake_all(&changed); }
static void record(void *c,unsigned h,const char *what)
{
    (void)c;struct ndis_native *n __attribute__((cleanup(ndis_installed_native_release)))=ndis_installed_native_acquire(h);
    /* IO_DRIVER_CANCEL_TIMEOUT: the error is logged for the device that
     * owns the IRP (Microsoft "Canceling IRPs"). */
    klog("[ndis] %s: %s: a cancelled IRP was not completed within 5 minutes; disassociated from its thread",
         n && n->owner?n->owner:"ndis",what);
}
static const struct ndis_control_env env={.context=0,.hosts=NDIS_HOST_MAX,.services=services,.call=call,.result=result,
    .poll=poll,.stop=stop,.now=now,.sleep=nap,.unlock=unlock_table,.lock=lock_table,.wait=wait,.wake=wake,.kick=kick,
    .record=record};
/* nt_services.c irp_finish: a control request's IRP completed (or the
 * host's NT services stopped). Never blocks. */
void ndis_nt_control_completed(void *context)
{ (void)context;kicked=true;kwait_wake_all(&changed); }
static bool kicked_ready(void *arg) { (void)arg;return kicked; }
static void service(void *arg)
{
    (void)arg;
    for(;;) {
        uint64_t due=UINT64_MAX;
        kmutex_lock(&lock);
        kicked=false;
        int work=ndis_control_service(&table,&env,&due);
        kmutex_unlock(&lock);
        uint64_t ticks=UINT64_MAX;
        if(work && due!=UINT64_MAX) {
            const uint64_t current=ndis_execution_now();
            uint64_t ms=due>current?(due-current)/1000u+1u:1u;
            if(ms>60000u) ms=60000u;
            ticks=deadline_after_ms((uint32_t)ms);
        }
        (void)kwait_wait_until(&changed,kicked_ready,0,ticks);
    }
}
/* The background task, started with the first request (table mutex held). */
static void background_start(void)
{
    if(background) return;
    background=task_create_kernel("ndis-ctldev",service,0,P_DEVICE);
    if(background) task_start(background);
}
/* nt_services.h link_taken: the \\.\ name space is global across hosts. */
bool ndis_control_link_owned(void *ctx,const char *leaf)
{
    uint32_t flags=irq_save();unsigned except=NDIS_HOST_MAX;
    for(unsigned h=0;h<NDIS_HOST_MAX;h++) if(ndis_installed_native(h)==ctx) { except=h;break; }
    bool taken=ndis_control_link_taken(&env,leaf,except);irq_restore(flags);return taken;
}
void ndis_control_inventory_detach(void (*unlink)(void *),void *context)
{
    kmutex_lock(&lock);unlink(context);kmutex_unlock(&lock);
}
int32_t ndis_device_syscall(uint32_t address,uint32_t bytes)
{
    struct process *p=proc_current();
    if(!p) return -EFAULT;
    if(!sysvc_admin(p->subject)) return -EPERM;                     /* before the caller's record is read */
    if(bytes!=sizeof(struct ciuki_ndis_device) && bytes!=CIUKI_NDIS_DEVICE_SIZE1) return -EINVAL;
    if(address>UINT32_MAX-bytes || !ua_range(p->memory,address,bytes,PROT_READ|PROT_WRITE)) return -EFAULT;
    struct ciuki_ndis_device d;
    memset(&d,0,sizeof(d));
    int e=copy_from_user(&d,address,bytes);
    if(e) return e;
    const bool v1=bytes==CIUKI_NDIS_DEVICE_SIZE1;
    if(d.version!=(v1?CIUKI_NDIS_DEVICE_VERSION1:CIUKI_NDIS_DEVICE_VERSION) || d.size!=bytes ||
       d.operation<CIUKI_NDIS_DEVICE_OPEN || d.operation>(v1?CIUKI_NDIS_DEVICE_CLOSE:CIUKI_NDIS_DEVICE_CANCEL_SYNC)) return -EINVAL;
    if(v1) d.flags=d.request=d.thread=d.reserved=0;
    if(d.reserved) return -EINVAL;
    const bool ioctl=d.operation==CIUKI_NDIS_DEVICE_IOCTL,wait_op=d.operation==CIUKI_NDIS_DEVICE_WAIT;
    if(!ioctl) d.input_bytes=d.output_bytes=0;
    if(d.input_bytes>CIUKI_NDIS_DEVICE_BUFFER_MAX || d.output_bytes>CIUKI_NDIS_DEVICE_BUFFER_MAX) return -E2BIG;
    if((d.input_bytes && (d.input>UINT32_MAX-d.input_bytes || !ua_range(p->memory,d.input,d.input_bytes,PROT_READ))) ||
       (d.output_bytes && (d.output>UINT32_MAX-d.output_bytes || !ua_range(p->memory,d.output,d.output_bytes,PROT_WRITE))))
        return -EFAULT;
    struct proc_thread *thread=proc_thread_for(g_current);
    struct ndis_control_io io={.operation=d.operation,.owner=p->pid,.handle=d.handle,.access=d.access,.share=d.share,
                               .code=d.code,.input_bytes=d.input_bytes,.output_bytes=d.output_bytes,
                               .thread=thread?thread->tid:0,.request=d.request,.target=d.thread,.user_output=d.output};
    if(d.operation==CIUKI_NDIS_DEVICE_OPEN) io.flags=d.flags&CIUKI_NDIS_DEVICE_OVERLAPPED;
    if(d.operation==CIUKI_NDIS_DEVICE_CANCEL) io.flags=d.flags&CIUKI_NDIS_DEVICE_CANCEL_THREAD;
    memcpy(io.name,d.name,sizeof(io.name));
    /* WAIT writes the output to the buffer its IOCTL named. */
    uint32_t out_address=d.output,out_bytes=d.output_bytes;
    if(wait_op) {
        kmutex_lock(&lock);
        e=ndis_control_request_output(&table,p->pid,d.request,&out_address,&out_bytes);
        kmutex_unlock(&lock);
        if(e) return e;
        io.output_bytes=out_bytes;
    }
    /* Staging copies (at most 64 KiB each; the kernel heap's classes are
     * smaller): network-owned pages, as the NDIS hosts' other buffers. */
    void *in=d.input_bytes?desktop_buffer_alloc(d.input_bytes,MM_NET):0,*out=out_bytes?desktop_buffer_alloc(out_bytes,MM_NET):0;
    if((d.input_bytes && !in) || (out_bytes && !out)) {
        if(in) desktop_buffer_free(in,d.input_bytes,MM_NET);
        if(out) desktop_buffer_free(out,out_bytes,MM_NET);
        return -ENOMEM;
    }
    io.input=in;io.output=out;
    /* METHOD_IN_DIRECT/OUT_DIRECT/NEITHER: the driver sees the caller's
     * output buffer as it is (Windows maps those pages). */
    e=(in && copy_from_user(in,d.input,d.input_bytes)) || (ioctl && out && (d.code&3u) && copy_from_user(out,d.output,d.output_bytes))?-EFAULT:0;
    if(!e && out && !(ioctl && (d.code&3u))) memset(out,0,out_bytes);
    if(!e) {
        kmutex_lock(&lock);
        background_start();
        e=ndis_control_execute(&table,&env,&io);
        kmutex_unlock(&lock);
    }
    if(!e && io.written) e=copy_to_user(out_address,out,io.written<out_bytes?io.written:out_bytes);
    if(in) desktop_buffer_free(in,d.input_bytes,MM_NET);
    if(out) desktop_buffer_free(out,out_bytes,MM_NET);
    if(e) return e;
    d.handle=io.handle;d.status=io.status;d.information=io.information;d.output_written=io.written;
    if(!v1) d.request=io.request;
    return copy_to_user(address,&d,bytes);
}
/* A process's handles close as Windows closes them at exit (after
 * IoCancelThreadIo): marked here from the module worker (the exit path does
 * not wait for the table), carried out by the background task. */
static void process_exit(void *arg)
{
    const uint32_t pid=(uint32_t)(uintptr_t)arg;
    kmutex_lock(&lock);
    unsigned n=ndis_control_process_exit(&table,&env,pid);
    kmutex_unlock(&lock);
    if(n) klog("[ndis] process %u exited with %u control device handle(s)/request(s): cancelling and closing",pid,n);
}
void ndis_device_process_exit(struct process *p)
{
    if(p && background) (void)kmod_worker_queue(process_exit,(void *)(uintptr_t)p->pid);
}
/* A thread's exit cancels the IRPs it issued (Microsoft "Canceling IRPs":
 * "The system cancels unprocessed IRPs if the thread that initiated the I/O
 * request exits"): the (process, thread) pairs wait in a small ring for the
 * module worker. A full ring leaves them to the process's exit. */
#define EXITS 16u
static struct { uint32_t pid,tid; } exits[EXITS];
static unsigned exit_count;
static void thread_exits(void *arg)
{
    (void)arg;
    for(;;) {
        uint32_t flags=irq_save();
        if(!exit_count) { irq_restore(flags);return; }
        const uint32_t pid=exits[exit_count-1].pid,tid=exits[exit_count-1].tid;exit_count--;
        irq_restore(flags);
        kmutex_lock(&lock);
        (void)ndis_control_thread_exit(&table,&env,pid,tid);
        kmutex_unlock(&lock);
    }
}
void ndis_device_thread_exit(struct proc_thread *t)
{
    if(!t || !t->process || !background) return;
    uint32_t flags=irq_save();
    bool queue=exit_count<EXITS;
    if(queue) { exits[exit_count].pid=t->process->pid;exits[exit_count].tid=t->tid;exit_count++; }
    irq_restore(flags);
    if(queue) (void)kmod_worker_queue(thread_exits,0);
}
