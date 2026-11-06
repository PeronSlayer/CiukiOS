/* DOS RAW capture into the common native spool queue.
 * Contract and research: docs/design/printing-dos.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/process.h>
#include <ciuki/signal.h>
#include <ciuki/security.h> /* sec-user-05 */
#include "dosvm_internal.h"
/* Private on-disk protocol shared with the native spool producer. */
#include "../../../apps/libprint/print.h"

_Static_assert(sizeof(struct cp_job)==424,"native spool record");
/* sec-user-05: a VM with a committed profile (dos_identity.h) captures into
 * its creator's own queue, <profile>\SETTINGS\SPOOL, which that session's
 * print worker services (apps/libprint/print.c); the machine queue
 * C:\WINDOWS\SPOOL (administrator-writable) remains for the interim
 * bootstrap session and kernel-internal VMs. The printer configuration is
 * always the machine's C:\WINDOWS\SPOOL\printers. */
#define PRINT_PATH 160u
static void print_queue(const struct dosvm *v,char *out,unsigned size)
{
    if (!v->identity.profile[0]) { ksnprintf(out,size,"C:\\WINDOWS\\SPOOL"); return; }
    ksnprintf(out,size,"C:%s\\SETTINGS\\SPOOL",v->identity.profile);
    for (char *c=out+2;*c;c++) if (*c=='/') *c='\\';
}
static void print_path(const struct dosvm *v,char *out,unsigned size,unsigned slot,const char *leaf)
{
    char queue[PRINT_PATH]; print_queue(v,queue,sizeof(queue));
    ksnprintf(out,size,"%s\\j%03u%s",queue,slot,leaf);
}
static int print_open(struct dosvm *v,struct dosvm_print_capture *p)
{
    char queue[PRINT_PATH]; print_queue(v,queue,sizeof(queue));
    int e=0;
    if (v->identity.profile[0]) { /* SETTINGS below the committed root, then the queue */
        char settings[PRINT_PATH]; size_t n=strlen(queue)-(sizeof("\\SPOOL")-1);
        memcpy(settings,queue,n); settings[n]=0;
        e=vfs_mkdir(&v->disk_table,settings,0);
        if (e && e!=-FS_EEXIST) return px_error(e);
    }
    e=vfs_mkdir(&v->disk_table,queue,0);
    if (e && e!=-FS_EEXIST) return px_error(e);
    char path[PRINT_PATH];
    if (!p->slot) {
        for (unsigned id=1;id<=CP_JOBS;id++) {
            print_path(v,path,sizeof(path),id,"");
            e=vfs_mkdir(&v->disk_table,path,0);
            if (!e) { p->slot=id; break; }
            if (e!=-FS_EEXIST) return px_error(e);
        }
        if (!p->slot) return -ENOSPC;
    }
    print_path(v,path,sizeof(path),p->slot,"\\data");
    /* The worker may recover capture metadata only after this exclusive
     * handle disappears (VM teardown or reboot). Never recover a live job. */
    int fd=vfs_open(&v->disk_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) return px_error(fd);
    uint64_t at;
    e=vfs_seek(&v->disk_table,fd,p->bytes,VFS_SEEK_SET,&at);
    if (e) { vfs_close(&v->disk_table,fd); return px_error(e); }
    p->fd=fd; p->opened=true; return 0;
}
/* Require a complete fixed record before using its header; an in-progress
 * temporary file may already have a valid header while its body is short. */
static int print_config_header(struct dosvm *v,const char *path,uint32_t header[3])
{
    int fd=vfs_open(&v->disk_table,path,VFS_READ,VFS_DENY_NONE,0);
    if (fd<0) return px_error(fd);
    uint8_t buffer[64]; size_t at=0; int e=0;
    while (at<sizeof(struct cp_config)) {
        size_t want=sizeof(struct cp_config)-at,n=0;
        if (want>sizeof(buffer)) want=sizeof(buffer);
        e=vfs_read(&v->disk_table,fd,buffer,want,&n);
        if (e) break;
        if (!n || n>want) { e=-FS_EIO; break; }
        if (at<3*sizeof(uint32_t)) {
            size_t take=3*sizeof(uint32_t)-at;
            if (take>n) take=n;
            memcpy((uint8_t *)header+at,buffer,take);
        }
        at+=n;
    }
    int closed=vfs_close(&v->disk_table,fd);
    return px_error(e ? e : closed);
}
static int print_default_printer(struct dosvm *v,uint32_t *printer)
{
    uint32_t header[3];
    int e=print_config_header(v,"C:\\WINDOWS\\SPOOL\\printers",header);
    if (e==-FS_ENOENT) {
        e=print_config_header(v,"C:\\WINDOWS\\SPOOL\\printers.bak",header);
        if (e==-FS_ENOENT) { *printer=0; return 0; }
        if (e) return e;
        /* A complete backup proves replacement of an existing config.
         * Only then may a complete temporary config supersede it. */
        uint32_t replacement[3];
        if (!print_config_header(v,"C:\\WINDOWS\\SPOOL\\printers.tmp",replacement))
            memcpy(header,replacement,sizeof(header));
    } else if (e) return e;
    if (header[0]!=CP_CONFIG_MAGIC || header[1]!=1 || header[2]>=CP_PRINTERS)
        return -EINVAL;
    *printer=header[2]; return 0;
}
static int print_record(struct dosvm *v,struct dosvm_print_capture *p,unsigned port,bool final)
{
    struct cp_job job={.magic=CP_JOB_MAGIC,.version=1,.id=p->slot,
        .bytes=p->bytes,.page={612,792,0,36,36,36,36,1,0,0}};
    int e=print_default_printer(v,&job.printer);
    if (e) return e;
    size_t n=0;
    ksnprintf(job.title,sizeof(job.title),"DOS LPT%u VM %u",port+1,v->info.key.id);
    char temp[PRINT_PATH],path[PRINT_PATH],backup[PRINT_PATH];
    print_path(v,temp,sizeof(temp),p->slot,final ? "\\job.tmp" : "\\capture.tmp");
    print_path(v,path,sizeof(path),p->slot,final ? "\\job" : "\\capture");
    int fd=vfs_open(&v->disk_table,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_WRITE,0);
    if (fd<0) return px_error(fd);
    e=vfs_write(&v->disk_table,fd,&job,sizeof(job),&n);
    if (!e && n!=sizeof(job)) e=-FS_EIO;
    if (!e) e=vfs_commit(&v->disk_table,fd);
    int closed=vfs_close(&v->disk_table,fd);
    if (!e) e=closed;
    if (!e && !final) {
        print_path(v,backup,sizeof(backup),p->slot,"\\capture.bak");
        e=vfs_rename(&v->disk_table,path,backup);
        if (e==-FS_EEXIST) {
            /* lookup(from) precedes the destination check in vfs_rename.
             * Only an existing complete capture may replace its backup;
             * after an interrupted rename preserve the lone backup. */
            e=vfs_delete(&v->disk_table,backup);
            if (!e) e=vfs_rename(&v->disk_table,path,backup);
        }
        if (e==-FS_ENOENT) e=0;
    }
    if (!e) e=vfs_rename(&v->disk_table,temp,path);
    if (!e && !final) (void)vfs_delete(&v->disk_table,backup);
    if (e) return px_error(e);
    return 0;
}
/* The spool worker's doorbell (apps/libprint/print.h, cp_service_notify):
 * Windows 98's print spooler VxD hands captured DOS output to the 32-bit
 * spooler; here the published job rings the worker, which otherwise sleeps.
 * SIGCHLD to the PID in worker.lock\owner; its default action is to
 * ignore, so a record left by an earlier boot cannot harm another process. */
#pragma weak security_credential
static void print_ring(struct dosvm *v)
{
    uint32_t pid=0; size_t n=0;
    char owner[PRINT_PATH]; print_queue(v,owner,sizeof(owner));
    size_t used=strlen(owner);
    ksnprintf(owner+used,sizeof(owner)-used,"\\worker.lock\\owner");
    int fd=vfs_open(&v->disk_table,owner,VFS_READ,VFS_DENY_NONE,0);
    if (fd<0) return;
    int e=vfs_read(&v->disk_table,fd,&pid,sizeof(pid),&n);
    (void)vfs_close(&v->disk_table,fd);
    if (e || n!=sizeof(pid) || !pid) return;
    struct process *p=proc_find(pid);
    if (!p || p->state!=PROC_LIVE) return;
    /* sec-user-05: a profile queue's owner record is user data; it rings
     * only a worker of the VM creator's own uid and session. */
    if (v->identity.profile[0]) {
        const struct ciuki_credential *c=security_credential ? security_credential(p) : 0;
        if (!c || c->uid!=v->identity.credential.uid || c->session_id!=v->identity.credential.session_id) return;
    }
    proc_signal_post(p,0,SIGCHLD,0);
}
int dosvm_print_byte(struct dosvm *v,uint8_t byte)
{
    return dosvm_print_port_byte(v,0,byte);
}
int dosvm_print_port_byte(struct dosvm *v,unsigned slot,uint8_t byte)
{
    if (!v || v->info.state>=DOSVM_STOPPING) return -ENODEV;
    return dosvm_print_pending_byte(v,slot,byte);
}
int dosvm_print_pending_byte(struct dosvm *v,unsigned slot,uint8_t byte)
{
    if (!v || v->info.state==DOSVM_DEAD) return -ENODEV;
    if (slot>=3) return -EINVAL;
    struct dosvm_print_capture *p=slot ? &v->print_extra[slot-1] : &v->print_capture;
    if (!p->enabled) return -ENODEV;
    if (p->busy || p->finish || p->failed || p->used==sizeof(p->buffer)) return -EAGAIN;
    p->buffer[p->used++]=byte; p->last_byte=g_ticks;
    if (byte==12 || p->bytes+p->used==CP_MAX_BYTES) p->finish=true;
    return 0;
}
static int print_flush(struct dosvm *v,unsigned slot,bool final)
{
    struct dosvm_print_capture *p=slot ? &v->print_extra[slot-1] : &v->print_capture;
    if (!p->enabled || (!p->used && !p->slot)) return 0;
    if (!v->table_ready) return -ENODEV;
    if (p->busy) return -EBUSY;
    p->busy=true;
    if (final) p->finish=true;
    int e=0;
    if (!p->opened && p->used) e=print_open(v,p);
    if (!e && p->used) {
        size_t n=0;
        e=vfs_write(&v->disk_table,p->fd,p->buffer,p->used,&n);
        if (n>p->used) n=0; /* a broken backend must not overrun capture state */
        p->bytes+=(uint32_t)n; p->used-=(unsigned)n;
        memmove(p->buffer,p->buffer+n,p->used);
        if (e) e=px_error(e);
        else if (p->used) e=-EIO;
    }
    if (!e && p->opened) {
        e=px_error(vfs_commit(&v->disk_table,p->fd));
        if (!e) e=print_record(v,p,slot,false);
    }
    if (!e && p->finish) {
        e=print_record(v,p,slot,true);
        if (!e) {
            /* Publication precedes release of the data lease, so a worker
             * cannot race recovery against the final rename. The job owns
             * the durable data now; never republish it after a close error. */
            if (p->opened) (void)vfs_close(&v->disk_table,p->fd);
            p->opened=false; p->slot=p->bytes=0; p->finish=p->failed=false;
            print_ring(v);
        }
    }
    p->failed=e!=0;
    if (e) p->retry_tick=g_ticks;
    p->busy=false;
    return e;
}
int dosvm_print_flush(struct dosvm *v,bool final)
{
    int error=0;
    /* At shutdown drain the maximum 16*128 ECP RLE bytes per port as well
     * as the ordinary capture buffer. Each service turn handles 16 bytes. */
    for (unsigned turn=0;turn<(final ? 129u : 1u);turn++) {
        dosvm_lpt_service(v);
        bool pending=false;
        for (unsigned slot=0;slot<3;slot++) {
            struct dosvm_print_capture *p=slot ? &v->print_extra[slot-1] : &v->print_capture;
            int e=print_flush(v,slot,final && !p->fifo_count);
            if (!error) error=e;
            if (slot<2 && (p->ecr>>5)!=6 && p->fifo_count) pending=true;
        }
        if (error || !pending) break;
        if (final && turn==128) error=-EAGAIN;
    }
    return error;
}
void dosvm_print_service(struct dosvm *v)
{
    dosvm_lpt_service(v);
    for (unsigned slot=0;slot<3;slot++) {
        struct dosvm_print_capture *p=slot ? &v->print_extra[slot-1] : &v->print_capture;
        if (p->failed && g_ticks-p->retry_tick<1000) continue;
        bool aged=g_ticks-p->last_byte>=5000;
        if (p->finish || p->used==sizeof(p->buffer) ||
            ((p->used || p->slot) && aged))
            (void)print_flush(v,slot,aged);
    }
}
