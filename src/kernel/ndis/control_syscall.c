/* fx-ndis round 31 (lead decision 4): call 108 (CIUKI_SYS_NDIS_DEVICE), the
 * kernel binding of control_device.c: the installed NDIS hosts
 * (installed.c), the caller's privilege (administrators and SYSTEM, as call
 * 106), the user copies and the process-exit closes. One request at a time
 * system-wide (each bounded by NDIS_CONTROL_CALL_US per IRP).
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
bool sysvc_admin(const struct security_subject *);
static struct kmutex lock = KMUTEX_CLASS("ndis.control", KMUTEX_LEVEL_OUTER);
static struct ndis_control table;
static struct ndis_native *native_at(unsigned h)
{
    struct ndis_native *n=ndis_installed_native(h);
    return n && ndis_host_live(&n->host)?n:0;
}
static struct ndis_nt_services *services(void *c,unsigned h,uint32_t *generation)
{
    (void)c;struct ndis_native *n=native_at(h);
    if(!n) return 0;
    *generation=n->host.generation;return &n->services;
}
static int call(void *c,unsigned h,uint32_t routine,const uint32_t args[2],uint32_t *token)
{ (void)c;struct ndis_native *n=native_at(h);return n && ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,2,args,ndis_execution_now(),token); }
static int result(void *c,unsigned h,uint32_t token,uint32_t *status)
{ (void)c;struct ndis_native *n=native_at(h);return n && ndis_native_take_result(n,n->host.generation,token,status); }
static void poll(void *c,unsigned h) { (void)c;struct ndis_native *n=native_at(h);if(n) ndis_native_poll(n); }
static void stop(void *c,unsigned h,const char *why,uint32_t routine)
{
    (void)c;struct ndis_native *n=native_at(h);
    if(!n) return;
    klog("[ndis] %s: control device request stopped the host (%s)",n->owner?n->owner:"ndis",why);
    ndis_host_stop(&n->host,why,0,routine,ndis_execution_now());
}
static uint64_t now(void *c) { (void)c;return ndis_execution_now(); }
static void nap(void *c) { (void)c;task_sleep_ms(1); }
static const struct ndis_control_env env={0,NDIS_HOST_MAX,services,call,result,poll,stop,now,nap};
/* nt_services.h link_taken: the \\.\ name space is global across hosts. */
bool ndis_control_link_owned(void *ctx,const char *leaf)
{
    for(unsigned h=0;h<NDIS_HOST_MAX;h++) if(ndis_installed_native(h)==ctx) return ndis_control_link_taken(&env,leaf,h);
    return ndis_control_link_taken(&env,leaf,NDIS_HOST_MAX);
}
int32_t ndis_device_syscall(uint32_t address,uint32_t bytes)
{
    struct process *p=proc_current();
    if(!p) return -EFAULT;
    if(!sysvc_admin(p->subject)) return -EPERM;                     /* before the caller's record is read */
    if(bytes!=sizeof(struct ciuki_ndis_device)) return -EINVAL;
    if(address>UINT32_MAX-bytes || !ua_range(p->memory,address,bytes,PROT_READ|PROT_WRITE)) return -EFAULT;
    struct ciuki_ndis_device d;
    int e=copy_from_user(&d,address,sizeof(d));
    if(e) return e;
    if(d.version!=CIUKI_NDIS_DEVICE_VERSION || d.size!=sizeof(d) ||
       d.operation<CIUKI_NDIS_DEVICE_OPEN || d.operation>CIUKI_NDIS_DEVICE_CLOSE) return -EINVAL;
    const bool ioctl=d.operation==CIUKI_NDIS_DEVICE_IOCTL;
    if(!ioctl) d.input_bytes=d.output_bytes=0;
    if(d.input_bytes>CIUKI_NDIS_DEVICE_BUFFER_MAX || d.output_bytes>CIUKI_NDIS_DEVICE_BUFFER_MAX) return -E2BIG;
    if((d.input_bytes && (d.input>UINT32_MAX-d.input_bytes || !ua_range(p->memory,d.input,d.input_bytes,PROT_READ))) ||
       (d.output_bytes && (d.output>UINT32_MAX-d.output_bytes || !ua_range(p->memory,d.output,d.output_bytes,PROT_WRITE))))
        return -EFAULT;
    struct ndis_control_io io={.operation=d.operation,.owner=p->pid,.handle=d.handle,.access=d.access,.share=d.share,
                               .code=d.code,.input_bytes=d.input_bytes,.output_bytes=d.output_bytes};
    memcpy(io.name,d.name,sizeof(io.name));
    /* Staging copies (at most 64 KiB each; the kernel heap's classes are
     * smaller): network-owned pages, as the NDIS hosts' other buffers. */
    void *in=d.input_bytes?desktop_buffer_alloc(d.input_bytes,MM_NET):0,*out=d.output_bytes?desktop_buffer_alloc(d.output_bytes,MM_NET):0;
    if((d.input_bytes && !in) || (d.output_bytes && !out)) {
        if(in) desktop_buffer_free(in,d.input_bytes,MM_NET);
        if(out) desktop_buffer_free(out,d.output_bytes,MM_NET);
        return -ENOMEM;
    }
    io.input=in;io.output=out;
    /* METHOD_IN_DIRECT/OUT_DIRECT/NEITHER: the driver sees the caller's
     * output buffer as it is (Windows maps those pages). */
    e=(in && copy_from_user(in,d.input,d.input_bytes)) || (out && (d.code&3u) && copy_from_user(out,d.output,d.output_bytes))?-EFAULT:0;
    if(!e && out && !(d.code&3u)) memset(out,0,d.output_bytes);
    if(!e) {
        kmutex_lock(&lock);
        e=ndis_control_execute(&table,&env,&io);
        kmutex_unlock(&lock);
    }
    if(!e && io.written) e=copy_to_user(d.output,out,io.written);
    if(in) desktop_buffer_free(in,d.input_bytes,MM_NET);
    if(out) desktop_buffer_free(out,d.output_bytes,MM_NET);
    if(e) return e;
    d.handle=io.handle;d.status=io.status;d.information=io.information;d.output_written=io.written;
    return copy_to_user(address,&d,sizeof(d));
}
/* A process's handles close as Windows closes them at exit: IRP_MJ_CLEANUP
 * and IRP_MJ_CLOSE, sent from the module worker (the exit path does not
 * wait for a driver). */
static void close_orphans(void *arg)
{
    (void)arg;
    kmutex_lock(&lock);
    unsigned n=ndis_control_close_orphans(&table,&env);
    kmutex_unlock(&lock);
    if(n) klog("[ndis] closed %u control device handle(s) of exited processes",n);
}
void ndis_device_process_exit(struct process *p)
{
    if(p && ndis_control_process_exit(&table,p->pid)) (void)kmod_worker_queue(close_orphans,0);
}
