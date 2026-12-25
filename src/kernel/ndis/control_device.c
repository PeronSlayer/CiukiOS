/* fx-ndis round 31 (lead decision 4): call 110's handle table and request
 * sequence (control_device.h). The I/O manager's part of CreateFile,
 * DeviceIoControl and CloseHandle on a device object (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/file.c IopParseDevice, IopCloseFile / IopDeleteFile;
 * iofunc.c IopDeviceFsIoControl, IopPerformSynchronousRequest): the IRP is
 * built and dispatched by the host's NT services (nt_services.h
 * ndis_nt_control_begin/_end).
 *
 * fx-ndis round 32 (lead decision 2; docs/design/ndis-user-host.md "Round
 * 32: pended control IRPs, cancellation, overlapped I/O"). Sources: ReactOS
 * 0.4.15 ntoskrnl/io/iomgr/irp.c (IoCancelIrp, IoCancelThreadIo,
 * IopDisassociateThreadIrp), file.c (IopCloseFile: the synchronous file
 * object's lock, then IRP_MJ_CLEANUP; IopDeleteFile: IRP_MJ_CLOSE at the
 * last reference, which every IRP on the file object holds; NtCancelIoFile),
 * iofunc.c (IopDeviceFsIoControl: a synchronous file object's requests take
 * its lock; IopPerformSynchronousRequest waits without a time bound);
 * Microsoft "IRP_MJ_CLEANUP", "DispatchCleanup Routines", "Canceling IRPs",
 * "Implementing a Cancel Routine", CancelIo, CancelIoEx, CancelSynchronousIo
 * (copies in build/codex/r32/a/). Rules:
 *  - a dispatch routine must return within NDIS_CONTROL_CALL_US (a hang
 *    stops the host as a fault); an IRP it pended has no bound;
 *  - a synchronous file object serves one request at a time (its lock);
 *    CloseHandle waits for that lock, then sends IRP_MJ_CLEANUP, whose
 *    driver completes the file object's queued IRPs (the I/O manager does
 *    not cancel them at close); IRP_MJ_CLOSE goes when the file object's
 *    last IRP completed;
 *  - IoCancelIrp from user space (CancelIo waits for the cancelled IRPs,
 *    CancelIoEx and CancelSynchronousIo do not) and when the issuing thread
 *    or process ends (IoCancelThreadIo: a cancelled IRP not completed within
 *    5 minutes is disassociated, its driver named in the log, the host kept),
 *    after which an exited process's handles close;
 *  - an overlapped request the driver pended is collected with WAIT.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "control_device.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#define CONTROL_STATUS_PENDING 0x103u
#define CONTROL_STATUS_NOT_FOUND 0xc0000225u
#define CONTROL_STATUS_RESOURCES 0xc000009au
static void unlock(const struct ndis_control_env *e) { if(e->unlock) e->unlock(e->context); }
static void relock(const struct ndis_control_env *e) { if(e->lock) e->lock(e->context); }
static void wake(const struct ndis_control_env *e) { if(e->wake) e->wake(e->context); }
static void kick(const struct ndis_control_env *e) { if(e->kick) e->kick(e->context); }
static struct ndis_nt_services *host_of(const struct ndis_control_env *e,unsigned h,uint32_t generation)
{
    uint32_t now=0;
    struct ndis_nt_services *s=h<e->hosts?e->services(e->context,h,&now):0;
    return s && now==generation?s:0;
}
static struct ndis_control_handle *lookup(struct ndis_control *c,uint32_t id,uint32_t owner)
{
    if(!id) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++) {
        struct ndis_control_handle *k=&c->handle[i];
        if(k->live && k->handle && !k->orphan && k->id==id && k->owner==owner) return k;
    }
    return 0;
}
static struct ndis_control_handle *file_of(struct ndis_control *c,const struct ndis_control_request *rq)
{
    if(rq->handle>=NDIS_CONTROL_HANDLES) return 0;
    struct ndis_control_handle *k=&c->handle[rq->handle];
    return k->live && k->id==rq->handle_id?k:0;
}
/* The IRPs still in progress on the file object (each holds a reference:
 * IRP_MJ_CLOSE waits for them). A completed overlapped request whose result
 * waits for WAIT holds none. */
static struct ndis_nt_services *host_of(const struct ndis_control_env *,unsigned,uint32_t);
static unsigned outstanding(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint32_t id)
{
    unsigned n=0;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        struct ndis_control_request *rq=&c->request[i];
        if((rq->state!=NDIS_CR_DISPATCH && rq->state!=NDIS_CR_PENDING) || rq->handle!=slot || rq->handle_id!=id ||
           rq->major==NDIS_NT_IRP_MJ_CLOSE) continue;
        /* A pended IRP the driver completed since anyone looked. */
        const struct ndis_nt_services *s=rq->state==NDIS_CR_PENDING?host_of(e,rq->host,rq->generation):0;
        if(s && ndis_nt_control_done(s,rq->call)==1) { rq->state=NDIS_CR_COMPLETE;continue; }
        n++;
    }
    return n;
}
static int request_new(struct ndis_control *c,const struct ndis_control_handle *k,uint32_t owner,uint32_t thread,uint8_t major)
{
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) if(c->request[i].state==NDIS_CR_FREE) {
        struct ndis_control_request *rq=&c->request[i];
        memset(rq,0,sizeof(*rq));
        if(!++c->next_request) c->next_request=1;
        rq->id=c->next_request;rq->owner=owner;rq->thread=thread;rq->major=major;
        rq->call=NDIS_NT_CONTROL_CALLS;rq->handle=NDIS_CONTROL_HANDLES;rq->returned=NDIS_NT_PENDING;
        if(k) {
            rq->handle=(uint8_t)(k-c->handle);rq->handle_id=k->id;rq->host=k->host;rq->generation=k->generation;
            rq->open=k->open;
        }
        rq->state=NDIS_CR_DISPATCH;
        return (int)i;
    }
    return -1;
}
/* The file object's lock goes with the request that held it. */
static void file_unlock(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_request *rq)
{
    if(!rq->sync_lock) return;
    rq->sync_lock=false;
    struct ndis_control_handle *k=file_of(c,rq);
    if(k) k->busy=false;
    wake(e);
}
/* A closed file object's last IRP completed: its IRP_MJ_CLOSE is owed. */
static void file_check(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint32_t id)
{
    if(slot<NDIS_CONTROL_HANDLES && c->handle[slot].live && c->handle[slot].id==id && !c->handle[slot].handle &&
       !outstanding(c,e,slot,id)) kick(e);
}
static void request_free(struct ndis_control *c,const struct ndis_control_env *e,int ri)
{
    struct ndis_control_request *rq=&c->request[ri];
    file_unlock(c,e,rq);
    const unsigned slot=rq->handle;const uint32_t id=rq->handle_id;
    memset(rq,0,sizeof(*rq));
    wake(e);
    file_check(c,e,slot,id);
}
static void completed(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_request *rq)
{
    rq->state=NDIS_CR_COMPLETE;
    wake(e);
    file_check(c,e,rq->handle,rq->handle_id);
}
/* The host went: its file objects and requests went with it. */
static void file_gone(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint32_t id)
{
    if(slot<NDIS_CONTROL_HANDLES && c->handle[slot].live && c->handle[slot].id==id) memset(&c->handle[slot],0,sizeof(c->handle[slot]));
    wake(e);
}
/* A dispatch or cancel routine's return (called without the lock). */
static int routine_wait(const struct ndis_control_env *e,unsigned h,uint32_t generation,uint32_t token,uint32_t routine,
                        const char *hang,uint32_t *returned)
{
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CALL_US;
    for(;;) {
        if(!host_of(e,h,generation)) return -EIO;
        if(e->result(e->context,h,token,returned)) return 0;
        if(e->now(e->context)>=due) { e->stop(e->context,h,hang,routine);return -EIO; }
        e->poll(e->context,h);e->sleep(e->context);
    }
}
/* Build the request's IRP and run its dispatch routine (bounded). The
 * request is then PENDING (the driver pended it) or COMPLETE. */
static int dispatch(struct ndis_control *c,const struct ndis_control_env *e,int ri,const struct ndis_nt_control_request *q)
{
    struct ndis_control_request *rq=&c->request[ri];
    const unsigned h=rq->host;const uint32_t generation=rq->generation;
    unsigned open=NDIS_NT_CONTROL_OPENS,call=NDIS_NT_CONTROL_CALLS;uint32_t routine=0,args[2]={0,0},token=0;
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CALL_US;
    int r;
    for(;;) {
        struct ndis_nt_services *s=host_of(e,h,generation);
        if(!s) return -EIO;
        r=ndis_nt_control_begin(s,q,&open,&call,&routine,args);
        if(r!=3) break;                                              /* 3: an ISR runs in the host right now */
        if(e->now(e->context)>=due) return -EBUSY;
        unlock(e);e->poll(e->context,h);e->sleep(e->context);relock(e);
    }
    rq=&c->request[ri];
    if(r==2) {                                                       /* no call slot: IoAllocateIrp failed */
        rq->status=CONTROL_STATUS_RESOURCES;rq->information=0;rq->state=NDIS_CR_COMPLETE;return 0;
    }
    if(r!=1) return host_of(e,h,generation)?-EINVAL:-EIO;
    rq->call=(uint8_t)call;rq->open=(uint8_t)open;rq->returned=NDIS_NT_PENDING;
    if(routine) {
        if(!e->call(e->context,h,routine,args,&token)) { e->stop(e->context,h,"control-device-queue",routine);return -EIO; }
        uint32_t returned=NDIS_NT_PENDING;
        unlock(e);int w=routine_wait(e,h,generation,token,routine,"control-device-dispatch-hang",&returned);relock(e);
        if(w) return w;
        rq=&c->request[ri];rq->returned=returned;
    } else rq->returned=0;                                           /* answered by the kernel: complete now */
    struct ndis_nt_services *s=host_of(e,h,generation);
    if(!s) return -EIO;
    const int d=ndis_nt_control_done(s,call);
    if(d==1) completed(c,e,rq);
    else if(d==0 && rq->returned==NDIS_NT_PENDING) rq->state=NDIS_CR_PENDING;
    else {
        /* Returned without STATUS_PENDING and without completing its IRP:
         * the NT services record the contained fault (the host stops). */
        uint32_t status,information,written;
        (void)ndis_nt_control_end(s,call,rq->returned,&status,&information,0,0,&written);
        return -EIO;
    }
    return 0;
}
struct await_arg { struct ndis_control *c;const struct ndis_control_env *e;int ri;uint32_t id; };
static bool request_ready(void *p)
{
    const struct await_arg *a=p;const struct ndis_control_request *rq=&a->c->request[a->ri];
    if(rq->id!=a->id || rq->state!=NDIS_CR_PENDING) return true;
    const struct ndis_nt_services *s=host_of(a->e,rq->host,rq->generation);
    return !s || ndis_nt_control_done(s,rq->call)==1;
}
/* Wait, without a time bound, until the pended IRP completes. */
static int await(struct ndis_control *c,const struct ndis_control_env *e,int ri)
{
    const uint32_t id=c->request[ri].id;
    for(;;) {
        struct ndis_control_request *rq=&c->request[ri];
        if(rq->id!=id) return -EIO;
        if(rq->state==NDIS_CR_COMPLETE) return 0;
        const struct ndis_nt_services *s=host_of(e,rq->host,rq->generation);
        if(!s) return -EIO;
        if(ndis_nt_control_done(s,rq->call)==1) { completed(c,e,rq);return 0; }
        const unsigned h=rq->host;
        if(e->wait) {
            struct await_arg a={c,e,ri,id};
            unlock(e);int ok=e->wait(e->context,request_ready,&a,UINT64_MAX);relock(e);
            if(!ok) return -EINTR;
        } else { unlock(e);e->poll(e->context,h);e->sleep(e->context);relock(e); }
    }
}
/* The file object's record after one of its IRPs completed. */
static void file_after(struct ndis_control *c,const struct ndis_control_env *e,const struct ndis_control_request *rq,bool gone,uint32_t status)
{
    struct ndis_control_handle *k=file_of(c,rq);
    if(!k) return;
    if(gone) { file_gone(c,e,rq->handle,rq->handle_id);return; }
    if(rq->major==NDIS_NT_IRP_MJ_CREATE) {
        k->creating=false;
        if((int32_t)status<0) memset(k,0,sizeof(*k));             /* the open was released with the failed create */
        else if(rq->abandoned) { k->orphan=true;kick(e); }          /* its opener is gone: CLEANUP and CLOSE owed */
    } else if(rq->major==NDIS_NT_IRP_MJ_CLEANUP) { k->cleanup=true;kick(e); }
    else if(rq->major==NDIS_NT_IRP_MJ_CLOSE) memset(k,0,sizeof(*k));  /* the FILE_OBJECT went (IopDeleteFile) */
}
/* End a COMPLETE request: its results to output (NULL/0 discards them), the
 * call slot and the request freed. */
static int finish(struct ndis_control *c,const struct ndis_control_env *e,int ri,void *output,uint32_t capacity,
                  uint32_t *status,uint32_t *information,uint32_t *written)
{
    struct ndis_control_request *rq=&c->request[ri];
    *status=*information=*written=0;
    bool gone=false;int r=0;
    if(rq->call<NDIS_NT_CONTROL_CALLS) {
        struct ndis_nt_services *s=host_of(e,rq->host,rq->generation);
        int x=s?ndis_nt_control_end(s,rq->call,rq->returned,status,information,output,capacity,written):-1;
        if(x<=0) { gone=true;r=-EIO; }
    } else { *status=rq->status;*information=rq->information; }
    file_after(c,e,rq,gone,*status);
    request_free(c,e,ri);
    return r;
}
/* IoCancelThreadIo / a cancel request: the IRP is cancelled once; if it is
 * not complete when exit_due passes it is disassociated. */
static void abandon(struct ndis_control *c,const struct ndis_control_env *e,int ri)
{
    struct ndis_control_request *rq=&c->request[ri];
    rq->waited=false;rq->abandoned=true;rq->cancel_wanted=true;
    if(!rq->exit_due) rq->exit_due=e->now(e->context)+NDIS_CONTROL_CANCEL_US;
    kick(e);
}
/* The I/O manager's IoCancelIrp of a pended request: the driver's cancel
 * routine runs in the host holding the cancel spin lock (bounded as a
 * dispatch routine). 0 done (cancelled, or nothing to cancel), -EAGAIN
 * try later (the cancel lock is held, or another cancel of the host runs),
 * -EIO the host went. */
static int cancel_now(struct ndis_control *c,const struct ndis_control_env *e,int ri)
{
    struct ndis_control_request *rq=&c->request[ri];
    if(rq->state!=NDIS_CR_PENDING || rq->cancelled) return 0;
    const unsigned h=rq->host;const uint32_t generation=rq->generation,id=rq->id;const uint8_t call=rq->call;
    if(h>=32 || (c->cancelling&(1u<<h))) return -EAGAIN;
    struct ndis_nt_services *s=host_of(e,h,generation);
    if(!s) return -EIO;
    uint32_t routine=0,args[2]={0,0},token=0,returned=0;
    const int r=ndis_nt_control_cancel(s,call,&routine,args);
    if(r==2) return -EAGAIN;
    if(r<0) return -EIO;
    rq->cancelled=true;
    if(!r) return 0;                                                 /* no cancel routine: Cancel stays set */
    /* Registered before the host can take the call (the host never runs
     * between an enqueue and this kernel thread's next step, as the NT
     * DPC queue relies on: nt_runtime.c ndis_nt_dpc_insert). */
    if(!e->call(e->context,h,routine,args,&token) || !ndis_nt_control_cancel_queued(s,call,token)) {
        e->stop(e->context,h,"control-device-cancel-queue",routine);return -EIO;
    }
    c->cancelling|=1u<<h;
    unlock(e);int w=routine_wait(e,h,generation,token,routine,"control-device-cancel-hang",&returned);relock(e);
    c->cancelling&=~(1u<<h);
    if(w) return w;
    s=host_of(e,h,generation);
    if(!s || c->request[ri].id!=id || ndis_nt_control_cancel_end(s,call)<0) return -EIO;
    wake(e);
    return 0;
}
/* The synchronous file object's lock (IopLockFileObject): wait until no
 * request holds it. */
struct unbusy_arg { struct ndis_control *c;unsigned slot;uint32_t id; };
static bool unbusy_ready(void *p)
{ const struct unbusy_arg *a=p;const struct ndis_control_handle *k=&a->c->handle[a->slot];return !k->live || k->id!=a->id || !k->busy; }
static int file_lock_wait(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint32_t id)
{
    for(;;) {
        struct ndis_control_handle *k=&c->handle[slot];
        if(!k->live || k->id!=id) return -EBADF;
        if(!host_of(e,k->host,k->generation)) { file_gone(c,e,slot,id);return -EIO; }
        if(!k->busy) return 0;
        const unsigned h=k->host;
        if(e->wait) {
            struct unbusy_arg a={c,slot,id};
            unlock(e);int ok=e->wait(e->context,unbusy_ready,&a,UINT64_MAX);relock(e);
            if(!ok) return -EINTR;
        } else { unlock(e);e->poll(e->context,h);e->sleep(e->context);relock(e); }
    }
}
static int open_device(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io)
{
    unsigned length=0;while(length<sizeof(io->name) && io->name[length]) length++;
    if(!length || length==sizeof(io->name)) return -EINVAL;
    for(unsigned h=0;h<e->hosts;h++) {
        uint32_t generation=0;
        struct ndis_nt_services *s=e->services(e->context,h,&generation);
        if(!s) continue;
        int control=ndis_nt_control_find(s,io->name);
        if(control<0) continue;
        unsigned slot=0;while(slot<NDIS_CONTROL_HANDLES && c->handle[slot].live) slot++;
        if(slot==NDIS_CONTROL_HANDLES) return -EMFILE;
        struct ndis_control_handle *k=&c->handle[slot];
        if(!++c->next_id) c->next_id=1;
        *k=(struct ndis_control_handle){.id=c->next_id,.owner=io->owner,.generation=generation,.host=(uint16_t)h,
                                        .open=NDIS_NT_CONTROL_OPENS,.live=true,.creating=true,
                                        .overlapped=(io->flags&CIUKI_NDIS_DEVICE_OVERLAPPED)!=0};
        const uint32_t id=k->id;
        int ri=request_new(c,k,io->owner,io->thread,NDIS_NT_IRP_MJ_CREATE);
        if(ri<0) { memset(k,0,sizeof(*k));io->status=CONTROL_STATUS_RESOURCES;return 0; }
        struct ndis_nt_control_request q={.major=NDIS_NT_IRP_MJ_CREATE,.control=(unsigned)control,.access=io->access,
                                          .share=io->share,.overlapped=k->overlapped};
        int r=dispatch(c,e,ri,&q);
        if(r) { request_free(c,e,ri);if(c->handle[slot].id==id) memset(&c->handle[slot],0,sizeof(c->handle[slot]));return r; }
        if(c->handle[slot].id==id) c->handle[slot].open=c->request[ri].open;
        c->request[ri].open=c->handle[slot].open;
        c->request[ri].waited=true;
        r=await(c,e,ri);
        if(r==-EINTR) { abandon(c,e,ri);return r; }
        if(r) { request_free(c,e,ri);file_gone(c,e,slot,id);return r; }
        r=finish(c,e,ri,0,0,&io->status,&io->information,&io->written);
        if(r) return r;
        k=&c->handle[slot];
        if((int32_t)io->status<0 || !k->live || k->id!=id) return 0;   /* the driver failed the create */
        k->handle=true;io->handle=id;return 0;
    }
    return -ENOENT;
}
/* Send IRP_MJ_CLEANUP or IRP_MJ_CLOSE for the file object. wait: the
 * closing thread waits for it (IopCloseFile/IopDeleteFile); otherwise the
 * background request completes in a later service pass. */
static int file_request(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint8_t major,
                        uint32_t owner,uint32_t thread,bool wait_for_it)
{
    struct ndis_control_handle *k=&c->handle[slot];const uint32_t id=k->id;
    int ri=request_new(c,k,owner,thread,major);
    if(ri<0) { kick(e);return -EAGAIN; }
    c->request[ri].background=!wait_for_it;
    if(major==NDIS_NT_IRP_MJ_CLEANUP) k->cleanup_sent=true;else k->close_sent=true;
    struct ndis_nt_control_request q={.major=major,.open=k->open};
    int r=dispatch(c,e,ri,&q);
    if(r) {
        request_free(c,e,ri);
        if(r==-EIO) { file_gone(c,e,slot,id);return -EIO; }
        if(c->handle[slot].id==id) { if(major==NDIS_NT_IRP_MJ_CLEANUP) c->handle[slot].cleanup_sent=false;else c->handle[slot].close_sent=false; }
        kick(e);return r;
    }
    uint32_t status,information,written;
    if(!wait_for_it) {
        if(c->request[ri].state==NDIS_CR_COMPLETE) return finish(c,e,ri,0,0,&status,&information,&written);
        return 0;
    }
    c->request[ri].waited=true;
    r=await(c,e,ri);
    if(r==-EINTR) { c->request[ri].waited=false;c->request[ri].background=true;kick(e);return r; }
    if(r) { request_free(c,e,ri);file_gone(c,e,slot,id);return r; }
    return finish(c,e,ri,0,0,&status,&information,&written);
}
/* CloseHandle: the handle goes at once (no new request finds it); a
 * synchronous file object's lock is awaited, IRP_MJ_CLEANUP is sent and
 * awaited, and IRP_MJ_CLOSE follows now or when the last outstanding IRP
 * completes. The handle goes whatever the driver answers. */
static int close_handle(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_handle *k,
                        const struct ndis_control_io *io)
{
    const unsigned slot=(unsigned)(k-c->handle);const uint32_t id=k->id;
    k->handle=false;k->closing=true;                                /* this thread runs the sequence */
    if(!host_of(e,k->host,k->generation)) { file_gone(c,e,slot,id);return 0; }
    int r=0;
    if(!k->overlapped) r=file_lock_wait(c,e,slot,id);
    if(!r) r=file_request(c,e,slot,NDIS_NT_IRP_MJ_CLEANUP,io->owner,io->thread,true);
    if(!r && c->handle[slot].live && c->handle[slot].id==id && !outstanding(c,e,slot,id))
        r=file_request(c,e,slot,NDIS_NT_IRP_MJ_CLOSE,io->owner,io->thread,true);
    /* Whatever is left (IRP_MJ_CLOSE at the last IRP's completion, or the
     * rest of an interrupted sequence) is the background's. */
    if(c->handle[slot].live && c->handle[slot].id==id) { c->handle[slot].closing=false;kick(e); }
    return r==-EINTR?r:0;
}
static int ioctl_request(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_handle *k,struct ndis_control_io *io)
{
    const unsigned slot=(unsigned)(k-c->handle);const uint32_t id=k->id;
    if(!host_of(e,k->host,k->generation)) { file_gone(c,e,slot,id);return -EIO; }
    if(!k->overlapped) {
        int r=file_lock_wait(c,e,slot,id);
        if(r) return r;
        k=&c->handle[slot];
        if(!k->handle) return -EBADF;                               /* closed while this thread waited */
    }
    int ri=request_new(c,k,io->owner,io->thread,NDIS_NT_IRP_MJ_DEVICE_CONTROL);
    if(ri<0) { io->status=CONTROL_STATUS_RESOURCES;return 0; }
    struct ndis_control_request *rq=&c->request[ri];
    rq->async=k->overlapped;rq->user_output=io->user_output;rq->output_bytes=io->output_bytes;
    if(!k->overlapped) { k->busy=true;rq->sync_lock=true; }
    struct ndis_nt_control_request q={.major=NDIS_NT_IRP_MJ_DEVICE_CONTROL,.open=k->open,.code=io->code,
        .input=io->input,.input_bytes=io->input_bytes,.output=io->output,.output_bytes=io->output_bytes};
    int r=dispatch(c,e,ri,&q);
    if(r) { request_free(c,e,ri);if(r==-EIO) file_gone(c,e,slot,id);return r; }
    rq=&c->request[ri];
    if(rq->cancel_wanted && rq->state==NDIS_CR_PENDING && cancel_now(c,e,ri)==-EAGAIN) kick(e);
    rq=&c->request[ri];
    /* An overlapped request the driver pended returns STATUS_PENDING (even
     * when it completed meanwhile); WAIT collects it. */
    if(rq->async && rq->returned==NDIS_NT_PENDING && rq->call<NDIS_NT_CONTROL_CALLS && rq->state!=NDIS_CR_FREE) {
        io->status=CONTROL_STATUS_PENDING;io->request=rq->id;return 0;
    }
    rq->waited=true;
    r=await(c,e,ri);
    if(r==-EINTR) { abandon(c,e,ri);return r; }
    if(r) { request_free(c,e,ri);file_gone(c,e,slot,id);return r; }
    return finish(c,e,ri,io->output,io->output_bytes,&io->status,&io->information,&io->written);
}
static int find_request(const struct ndis_control *c,uint32_t owner,uint32_t id)
{
    if(!id) return -1;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++)
        if(c->request[i].state!=NDIS_CR_FREE && c->request[i].id==id && c->request[i].owner==owner) return (int)i;
    return -1;
}
static int wait_request(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io)
{
    int ri=find_request(c,io->owner,io->request);
    if(ri<0 || !c->request[ri].async || c->request[ri].abandoned || c->request[ri].background) return -ENOENT;
    if(c->request[ri].waited) return -EBUSY;
    c->request[ri].waited=true;
    const struct ndis_control_request copy=c->request[ri];
    int r=await(c,e,ri);
    if(r==-EINTR) { if(c->request[ri].id==copy.id) c->request[ri].waited=false;return r; }
    if(r) { if(c->request[ri].id==copy.id) request_free(c,e,ri);file_gone(c,e,copy.handle,copy.handle_id);return r; }
    return finish(c,e,ri,io->output,io->output_bytes,&io->status,&io->information,&io->written);
}
struct cancel_arg { struct ndis_control *c;const struct ndis_control_env *e;uint32_t id[NDIS_CONTROL_REQUESTS];unsigned count; };
static bool cancelled_ready(void *p)
{
    const struct cancel_arg *a=p;
    for(unsigned i=0;i<a->count;i++) {
        for(unsigned j=0;j<NDIS_CONTROL_REQUESTS;j++) {
            const struct ndis_control_request *rq=&a->c->request[j];
            if(rq->state!=NDIS_CR_PENDING || rq->id!=a->id[i]) continue;
            const struct ndis_nt_services *s=host_of(a->e,rq->host,rq->generation);
            if(s && ndis_nt_control_done(s,rq->call)!=1) return false;
        }
    }
    return true;
}
/* CANCEL (CancelIo, CancelIoEx) and CANCEL_SYNC (CancelSynchronousIo). */
static int cancel_requests(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io)
{
    const bool sync=io->operation==CIUKI_NDIS_DEVICE_CANCEL_SYNC,thread=!sync && (io->flags&CIUKI_NDIS_DEVICE_CANCEL_THREAD);
    const struct ndis_control_handle *k=0;
    if(!sync && !io->request) {
        k=lookup(c,io->handle,io->owner);
        if(!k) return -EBADF;
    }
    struct cancel_arg *list=0,local;
    list=&local;list->c=c;list->e=e;list->count=0;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        struct ndis_control_request *rq=&c->request[i];
        if(rq->state==NDIS_CR_PENDING) {                             /* a completed IRP is no longer cancelable */
            const struct ndis_nt_services *s=host_of(e,rq->host,rq->generation);
            if(s && ndis_nt_control_done(s,rq->call)==1) completed(c,e,rq);
        }
        if(rq->state!=NDIS_CR_DISPATCH && rq->state!=NDIS_CR_PENDING) continue;
        if(rq->owner!=io->owner || rq->background || rq->major!=NDIS_NT_IRP_MJ_DEVICE_CONTROL) continue;
        if(sync) { if(rq->async || rq->thread!=io->target) continue; }
        else if(io->request) { if(rq->id!=io->request) continue; }
        else if(rq->handle!=(unsigned)(k-c->handle) || rq->handle_id!=k->id || (thread && rq->thread!=io->thread)) continue;
        list->id[list->count++]=rq->id;
    }
    /* CancelIoEx and CancelSynchronousIo report ERROR_NOT_FOUND when nothing
     * was found; CancelIo succeeds (NtCancelIoFile returns STATUS_SUCCESS). */
    io->status=list->count || thread?0:CONTROL_STATUS_NOT_FOUND;
    for(unsigned n=0;n<list->count;n++) {
        int ri=find_request(c,io->owner,list->id[n]);
        if(ri<0) continue;
        struct ndis_control_request *rq=&c->request[ri];
        rq->cancel_wanted=true;
        /* A request still in its dispatch routine is cancelled when it
         * returns (its dispatcher sees cancel_wanted). */
        if(rq->state==NDIS_CR_PENDING) {
            int r=cancel_now(c,e,ri);
            if(r==-EAGAIN) kick(e);
            else if(r==-EIO) return -EIO;
        }
    }
    if(!thread || !list->count) return 0;
    /* CancelIo returns once the cancelled IRPs completed (NtCancelIoFile). */
    for(;;) {
        if(cancelled_ready(list)) return 0;
        if(e->wait) {
            unlock(e);int ok=e->wait(e->context,cancelled_ready,list,UINT64_MAX);relock(e);
            if(!ok) return -EINTR;
        } else {
            unlock(e);for(unsigned h=0;h<e->hosts;h++) e->poll(e->context,h);e->sleep(e->context);relock(e);
        }
    }
}
int ndis_control_execute(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io)
{
    if(!c || !e || !io) return -EINVAL;
    io->status=io->information=io->written=0;
    if(io->input_bytes>NDIS_NT_CONTROL_BUFFER || io->output_bytes>NDIS_NT_CONTROL_BUFFER) return -E2BIG;
    if((io->input_bytes && !io->input) || (io->output_bytes && !io->output)) return -EINVAL;
    switch(io->operation) {
    case CIUKI_NDIS_DEVICE_OPEN:io->handle=0;io->request=0;return open_device(c,e,io);
    case CIUKI_NDIS_DEVICE_WAIT:return wait_request(c,e,io);
    case CIUKI_NDIS_DEVICE_CANCEL:case CIUKI_NDIS_DEVICE_CANCEL_SYNC:return cancel_requests(c,e,io);
    case CIUKI_NDIS_DEVICE_CLOSE:case CIUKI_NDIS_DEVICE_IOCTL:break;
    default:return -EINVAL;
    }
    struct ndis_control_handle *k=lookup(c,io->handle,io->owner);
    if(!k) return -EBADF;
    if(io->operation==CIUKI_NDIS_DEVICE_CLOSE) return close_handle(c,e,k,io);
    io->request=0;
    return ioctl_request(c,e,k,io);
}
int ndis_control_request_output(const struct ndis_control *c,uint32_t owner,uint32_t request,uint32_t *address,uint32_t *bytes)
{
    if(!c || !address || !bytes) return -EINVAL;
    *address=*bytes=0;
    int ri=find_request(c,owner,request);
    if(ri<0 || !c->request[ri].async) return -ENOENT;
    *address=c->request[ri].user_output;*bytes=c->request[ri].output_bytes;return 0;
}
unsigned ndis_control_process_exit(struct ndis_control *c,const struct ndis_control_env *e,uint32_t owner)
{
    unsigned n=0;
    if(!c || !e) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++) {
        struct ndis_control_handle *k=&c->handle[i];
        if(k->live && k->owner==owner && !k->orphan) { k->orphan=true;k->handle=false;n++; }
    }
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CANCEL_US;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        struct ndis_control_request *rq=&c->request[i];
        if(rq->state==NDIS_CR_FREE || rq->owner!=owner || rq->background) continue;
        /* A request its thread still waits for is abandoned by that thread
         * as the exit interrupts it. */
        if(!rq->waited && rq->state!=NDIS_CR_DISPATCH) rq->abandoned=true;
        rq->cancel_wanted=true;
        if(!rq->exit_due) rq->exit_due=due;
        n++;
    }
    if(n) kick(e);
    return n;
}
unsigned ndis_control_thread_exit(struct ndis_control *c,const struct ndis_control_env *e,uint32_t owner,uint32_t thread)
{
    unsigned n=0;
    if(!c || !e) return 0;
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CANCEL_US;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        struct ndis_control_request *rq=&c->request[i];
        if(rq->state==NDIS_CR_FREE || rq->owner!=owner || rq->thread!=thread || rq->background || rq->exit_due) continue;
        rq->cancel_wanted=true;rq->exit_due=due;n++;
    }
    if(n) kick(e);
    return n;
}
/* An exited process's file object waits for the cancellation of its IRPs
 * (IoCancelThreadIo precedes the handle table's rundown). */
static bool cancels_pending(struct ndis_control *c,const struct ndis_control_env *e,unsigned slot,uint32_t id)
{
    (void)outstanding(c,e,slot,id);                                  /* completions observed */
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        const struct ndis_control_request *rq=&c->request[i];
        if(rq->state!=NDIS_CR_FREE && rq->handle==slot && rq->handle_id==id && !rq->background &&
           rq->state!=NDIS_CR_COMPLETE && !rq->disassociated) return true;
    }
    return false;
}
int ndis_control_service(struct ndis_control *c,const struct ndis_control_env *e,uint64_t *due)
{
    uint64_t next=UINT64_MAX;
    if(due) *due=UINT64_MAX;
    if(!c || !e) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) {
        struct ndis_control_request *rq=&c->request[i];
        /* A request in its dispatch routine belongs to its dispatcher; one a
         * thread waits for is cancelled here but finished by that thread. */
        if(rq->state==NDIS_CR_FREE || rq->state==NDIS_CR_DISPATCH) continue;
        struct ndis_nt_services *s=host_of(e,rq->host,rq->generation);
        if(!s) {
            if(!rq->waited) { const unsigned slot=rq->handle;const uint32_t id=rq->handle_id;request_free(c,e,(int)i);file_gone(c,e,slot,id); }
            continue;
        }
        if(rq->state==NDIS_CR_PENDING && rq->cancel_wanted && !rq->cancelled) {
            const uint32_t id=rq->id;
            const int r=cancel_now(c,e,(int)i);
            if(r==-EAGAIN) {
                const uint64_t retry=e->now(e->context)+NDIS_CONTROL_CANCEL_STEP_US;
                if(retry<next) next=retry;
            }
            rq=&c->request[i];
            if(rq->state==NDIS_CR_FREE || rq->id!=id) continue;
            s=host_of(e,rq->host,rq->generation);
            if(!s) continue;
        }
        if(rq->state==NDIS_CR_PENDING) {
            if(ndis_nt_control_done(s,rq->call)==1) completed(c,e,rq);
            else {
                if(rq->exit_due && !rq->disassociated) {
                    if(e->now(e->context)>=rq->exit_due) {
                        /* IopDisassociateThreadIrp: the IRP stays with its
                         * driver, the thread is released, an error is
                         * logged for the device (IO_DRIVER_CANCEL_TIMEOUT). */
                        rq->disassociated=true;file_unlock(c,e,rq);
                        if(e->record) e->record(e->context,rq->host,"control-device-cancel-timeout");
                    } else {
                        if(rq->exit_due<next) next=rq->exit_due;
                    }
                }
                continue;
            }
        }
        if(rq->waited) continue;
        if(rq->state==NDIS_CR_COMPLETE && (rq->abandoned || rq->background)) {
            uint32_t status,information,written;
            (void)finish(c,e,(int)i,0,0,&status,&information,&written);
        }
    }
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++) {
        struct ndis_control_handle *k=&c->handle[i];
        if(!k->live || k->handle || k->creating || k->closing) continue;
        const uint32_t id=k->id;
        if(!host_of(e,k->host,k->generation)) { file_gone(c,e,i,id);continue; }
        if(k->busy || (k->orphan && cancels_pending(c,e,i,id))) continue;
        if(!k->cleanup_sent && file_request(c,e,i,NDIS_NT_IRP_MJ_CLEANUP,k->owner,0,false)==-EAGAIN) {
            const uint64_t retry=e->now(e->context)+NDIS_CONTROL_CANCEL_STEP_US;   /* no request slot now */
            if(retry<next) next=retry;
            continue;
        }
        k=&c->handle[i];
        if(!k->live || k->id!=id || !k->cleanup || k->close_sent || outstanding(c,e,i,id)) continue;
        (void)file_request(c,e,i,NDIS_NT_IRP_MJ_CLOSE,k->owner,0,false);
    }
    if(due) *due=next;
    return next!=UINT64_MAX;
}
bool ndis_control_link_taken(const struct ndis_control_env *e,const char *leaf,unsigned except)
{
    if(!e || !leaf) return false;
    for(unsigned h=0;h<e->hosts;h++) {
        uint32_t generation;
        struct ndis_nt_services *s=h==except?0:e->services(e->context,h,&generation);
        if(s && ndis_nt_control_find(s,leaf)>=0) return true;
    }
    return false;
}
