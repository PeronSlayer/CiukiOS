/* fx-ndis round 31 (lead decision 4): call 108's handle table and request
 * sequence (control_device.h). The I/O manager's part of CreateFile,
 * DeviceIoControl and CloseHandle on a device object (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/file.c IopParseDevice, IopCloseFile / IopDeleteFile;
 * iofunc.c IopDeviceFsIoControl, IopPerformSynchronousRequest): the IRP is
 * built and dispatched by the host's NT services (nt_services.h
 * ndis_nt_control_begin/_end), the caller waits for it (synchronous file
 * objects), and the close sends IRP_MJ_CLEANUP when the last handle goes,
 * then IRP_MJ_CLOSE as the FILE_OBJECT is deleted. Each call is bounded
 * (NDIS_CONTROL_CALL_US): a routine that does not return, or an IRP not
 * completed, stops the driver's host as a fault, as every other host call.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "control_device.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
static struct ndis_control_handle *lookup(struct ndis_control *c,uint32_t id,uint32_t owner)
{
    if(!id) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++)
        if(c->handle[i].live && !c->handle[i].orphan && c->handle[i].id==id && c->handle[i].owner==owner) return &c->handle[i];
    return 0;
}
/* Wait until host h may take a request (one at a time per host), bounded. */
static struct ndis_nt_services *idle(const struct ndis_control_env *e,unsigned h,uint32_t *generation)
{
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CALL_US;
    for(;;) {
        struct ndis_nt_services *s=e->services(e->context,h,generation);
        if(!s) return 0;
        if(!s->control_call.live) return s;
        if(e->now(e->context)>=due) return 0;
        e->poll(e->context,h);e->sleep(e->context);
    }
}
/* One IRP on host h: begin, the dispatch routine in the host, its
 * completion. 0 with io->status, information and written set, or -errno. */
static int run(const struct ndis_control_env *e,unsigned h,uint32_t generation,const struct ndis_nt_control_request *q,
               unsigned *open,struct ndis_control_io *io)
{
    uint32_t now_generation=0;
    struct ndis_nt_services *s=idle(e,h,&now_generation);
    if(!s) return e->services(e->context,h,&now_generation)?-EBUSY:-EIO;
    if(now_generation!=generation) return -EIO;
    uint32_t routine=0,args[2],token=0,returned=NDIS_NT_PENDING;
    if(!ndis_nt_control_begin(s,q,open,&routine,args)) return e->services(e->context,h,&now_generation)?-EINVAL:-EIO;
    const uint64_t due=e->now(e->context)+NDIS_CONTROL_CALL_US;
    if(routine) {
        if(!e->call(e->context,h,routine,args,&token)) { e->stop(e->context,h,"control-device-queue",routine);return -EIO; }
        for(;;) {
            if(!e->services(e->context,h,&now_generation) || now_generation!=generation) return -EIO;
            if(e->result(e->context,h,token,&returned)) break;
            if(e->now(e->context)>=due) { e->stop(e->context,h,"control-device-dispatch-hang",routine);return -EIO; }
            e->poll(e->context,h);e->sleep(e->context);
        }
    }
    for(;;) {
        if(!e->services(e->context,h,&now_generation) || now_generation!=generation) return -EIO;
        int r=ndis_nt_control_end(s,returned,&io->status,&io->information,io->output,io->output_bytes,&io->written);
        if(r>0) return 0;
        if(r<0) return -EIO;                                        /* a contained fault: the host is stopped */
        if(e->now(e->context)>=due) { e->stop(e->context,h,"control-device-irp-pending",routine);return -EIO; }
        e->poll(e->context,h);e->sleep(e->context);
        returned=NDIS_NT_PENDING;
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
        struct ndis_nt_control_request q={.major=NDIS_NT_IRP_MJ_CREATE,.control=(unsigned)control,.access=io->access,.share=io->share};
        unsigned open=NDIS_NT_CONTROL_OPENS;
        int r=run(e,h,generation,&q,&open,io);
        if(r) return r;
        if((int32_t)io->status<0) return 0;                          /* the driver failed the create */
        if(open>=NDIS_NT_CONTROL_OPENS || c->handle[slot].live) return -EIO;
        if(!++c->next_id) c->next_id=1;
        c->handle[slot]=(struct ndis_control_handle){.id=c->next_id,.owner=io->owner,.generation=generation,
                                                     .host=(uint16_t)h,.open=(uint8_t)open,.live=true};
        io->handle=c->next_id;return 0;
    }
    return -ENOENT;
}
/* IRP_MJ_CLEANUP then IRP_MJ_CLOSE; the handle goes whatever they return
 * (CloseHandle does not fail on the driver's status). */
static int close_handle(const struct ndis_control_env *e,struct ndis_control_handle *k,struct ndis_control_io *io)
{
    struct ndis_control_handle handle=*k;
    memset(k,0,sizeof(*k));
    uint32_t generation=0;
    if(!e->services(e->context,handle.host,&generation) || generation!=handle.generation) return 0;   /* went with its host */
    unsigned open=handle.open;
    struct ndis_nt_control_request q={.major=NDIS_NT_IRP_MJ_CLEANUP,.open=open};
    int r=run(e,handle.host,handle.generation,&q,&open,io);
    if(r==-EIO) return 0;                                             /* the host stopped: the open went with it */
    if(r) return r;
    q.major=NDIS_NT_IRP_MJ_CLOSE;
    r=run(e,handle.host,handle.generation,&q,&open,io);
    return r==-EIO?0:r;
}
int ndis_control_execute(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io)
{
    if(!c || !e || !io) return -EINVAL;
    io->status=io->information=io->written=0;
    if(io->input_bytes>NDIS_NT_CONTROL_BUFFER || io->output_bytes>NDIS_NT_CONTROL_BUFFER) return -E2BIG;
    if((io->input_bytes && !io->input) || (io->output_bytes && !io->output)) return -EINVAL;
    if(io->operation==CIUKI_NDIS_DEVICE_OPEN) { io->handle=0;return open_device(c,e,io); }
    struct ndis_control_handle *k=lookup(c,io->handle,io->owner);
    if(!k) return -EBADF;
    if(io->operation==CIUKI_NDIS_DEVICE_CLOSE) return close_handle(e,k,io);
    if(io->operation!=CIUKI_NDIS_DEVICE_IOCTL) return -EINVAL;
    uint32_t generation=0;
    if(!e->services(e->context,k->host,&generation) || generation!=k->generation) {
        memset(k,0,sizeof(*k));return -EIO;                           /* the open went with its host */
    }
    unsigned open=k->open;
    struct ndis_nt_control_request q={.major=NDIS_NT_IRP_MJ_DEVICE_CONTROL,.open=open,.code=io->code,
        .input=io->input,.input_bytes=io->input_bytes,.output=io->output,.output_bytes=io->output_bytes};
    int r=run(e,k->host,k->generation,&q,&open,io);
    if(r==-EIO) memset(k,0,sizeof(*k));
    return r;
}
unsigned ndis_control_process_exit(struct ndis_control *c,uint32_t owner)
{
    unsigned n=0;
    if(!c) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++)
        if(c->handle[i].live && !c->handle[i].orphan && c->handle[i].owner==owner) { c->handle[i].orphan=true;n++; }
    return n;
}
unsigned ndis_control_close_orphans(struct ndis_control *c,const struct ndis_control_env *e)
{
    unsigned n=0;
    if(!c || !e) return 0;
    for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++) if(c->handle[i].live && c->handle[i].orphan) {
        struct ndis_control_io io;memset(&io,0,sizeof(io));
        (void)close_handle(e,&c->handle[i],&io);n++;
    }
    return n;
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
