/* DOS RAW capture into the common native spool queue.
 * Contract and research: docs/design/printing-dos.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/process.h>
#include <ciuki/signal.h>
#include <ciuki/security.h> /* sec-user-05 */
#include <ciuki/bootstat.h>
#include "dosvm_internal.h"
/* Private on-disk protocol shared with the native spool producer. */
#include "../../../apps/libprint/print.h"
#include "../../../apps/libprint/owner.h"
#pragma weak dosvm_dma_read
#pragma weak dosvm_dma_write
#pragma weak dosvm_irq_raise
#pragma weak dosvm_lpt_service_irq
#pragma weak dosvm_lpt_service
#pragma weak bootstat_status
static int print_default_printer(struct dosvm *,unsigned,uint32_t *);

_Static_assert(sizeof(struct cp_job)==424,"native spool record");
_Static_assert(sizeof(struct cp_capture)==16,"native capture record");
_Static_assert(sizeof(struct cp_config_file)==12+CP_MACHINE_PRINTERS*sizeof(struct cp_printer),"native printer list record");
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
static int print_open(struct dosvm *v,struct dosvm_print_capture *p,unsigned port)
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
    if(!p->owner_ready){
        struct cp_owner owner={.pid=v->owner_pid,.magic=CP_OWNER_MAGIC,.flags=CP_OWNER_DOS,.printer=CP_PRINTERS};
        struct ciuki_recovery_status status={0};
        if(bootstat_status){bootstat_status(&status);if(status.flags&CIUKI_RECOVERY_VALID)ksnprintf(owner.boot,sizeof(owner.boot),"boot-%u",status.boots);}
        e=print_default_printer(v,port,&owner.printer);if(e)return e;
        print_path(v,path,sizeof(path),p->slot,"\\owner");
        int fd=vfs_open(&v->disk_table,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_WRITE,0);
        if(fd<0)return px_error(fd);
        size_t n=0;e=vfs_write(&v->disk_table,fd,&owner,sizeof(owner),&n);
        if(!e && n!=sizeof(owner))e=-FS_EIO;
        if(!e)e=vfs_commit(&v->disk_table,fd);
        int closed=vfs_close(&v->disk_table,fd);if(e || closed)return px_error(e?e:closed);
        p->owner_ready=true;
    }
    print_path(v,path,sizeof(path),p->slot,"\\data");
    int fd=vfs_open(&v->disk_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_WRITE,0);
    if (fd<0) return px_error(fd);
    uint64_t at;
    e=vfs_seek(&v->disk_table,fd,p->bytes,VFS_SEEK_SET,&at);
    if (e) { vfs_close(&v->disk_table,fd); return px_error(e); }
    p->fd=fd; p->opened=true; return 0;
}
/* fx-pointprint continuation 19: the printer list a DOS VM routes to is the merge of the machine list (C:\WINDOWS\SPOOL\printers)
 * and the owner's connections (<queue>\CONNECTIONS, written by the user: libprint print.h struct cp_config_file). One
 * complete fixed record is scanned in 64-byte pieces (nothing of it is placed on the kernel stack): its header, which of its
 * slots are installed, and the first installed slot on the DOS port's native device. */
struct print_scan { uint32_t header[3]; uint8_t present; int route; };
/* Require a complete fixed record before using its header; an in-progress
 * temporary file may already have a valid header while its body is short. */
static int print_config_scan(struct dosvm *v,const char *path,unsigned port,struct print_scan *scan)
{
    int fd=vfs_open(&v->disk_table,path,VFS_READ,VFS_DENY_NONE,0);
    if (fd<0) return px_error(fd);
    uint8_t buffer[64]; size_t at=0; int e=0;
    struct cp_printer printer;char target[]="/dev/lpt0";target[8]=(char)('0'+port);
    scan->present=0;scan->route=-1;scan->header[0]=scan->header[1]=scan->header[2]=0;
    while (at<sizeof(struct cp_config_file)) {
        size_t want=sizeof(struct cp_config_file)-at,n=0;
        if (want>sizeof(buffer)) want=sizeof(buffer);
        e=vfs_read(&v->disk_table,fd,buffer,want,&n);
        if (e) break;
        if (!n || n>want) { e=-FS_EIO; break; }
        if (at<3*sizeof(uint32_t)) {
            size_t take=3*sizeof(uint32_t)-at;
            if (take>n) take=n;
            memcpy((uint8_t *)scan->header+at,buffer,take);
        }
        /* Stream port routing: the first installed printer on that native port owns it. */
        for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++){
            size_t start=__builtin_offsetof(struct cp_config_file,printers)+i*sizeof(printer),end=start+sizeof(printer);
            size_t lo=at>start?at:start,hi=at+n<end?at+n:end;
            if(hi<=lo)continue;
            memcpy((uint8_t *)&printer+(lo-start),buffer+(lo-at),hi-lo);
            if(hi==end && printer.present){
                scan->present|=(uint8_t)(1u<<i);
                if(scan->route<0 && !strncmp(printer.port,target,sizeof(target)))scan->route=(int)i;
            }
        }
        at+=n;
    }
    int closed=vfs_close(&v->disk_table,fd);
    return px_error(e ? e : closed);
}
/* A record with libprint's replacement protocol: the file, else its complete backup, which a complete temporary file supersedes.
 * -FS_ENOENT when neither exists. */
static int print_config_saved(struct dosvm *v,const char *file,unsigned port,struct print_scan *scan)
{
    char path[PRINT_PATH];
    ksnprintf(path,sizeof(path),"%s",file);
    int e=print_config_scan(v,path,port,scan);
    if (e!=-FS_ENOENT) return e;
    ksnprintf(path,sizeof(path),"%s.bak",file);
    e=print_config_scan(v,path,port,scan);
    if (e) return e;
    /* A complete backup proves replacement of an existing config.
     * Only then may a complete temporary config supersede it. */
    struct print_scan replacement;
    ksnprintf(path,sizeof(path),"%s.tmp",file);
    if (!print_config_scan(v,path,port,&replacement)) *scan=replacement;
    return 0;
}
/* fx-netprint: Windows 98 Capture Printer Port sends a DOS LPT port to a
 * (network) printer. <queue>\CAPTURE is libprint's struct cp_capture,
 * written with its .BAK replacement protocol; CP_PRINTERS when absent.
 * The record of earlier versions (CP_CAPTURE_MAGIC_V1) counted eight slots: its 8 and above mean no printer. */
static uint32_t print_captured(struct dosvm *v,unsigned port)
{
    static const char *const leaf[]={"\\CAPTURE","\\CAPTURE.BAK"};
    for (unsigned k=0;k<2;k++) {
        char path[PRINT_PATH]; print_queue(v,path,sizeof(path));
        size_t used=strlen(path); ksnprintf(path+used,sizeof(path)-used,"%s",leaf[k]);
        int fd=vfs_open(&v->disk_table,path,VFS_READ,VFS_DENY_NONE,0);
        if (fd<0) continue;
        struct cp_capture c; size_t n=0;
        int e=vfs_read(&v->disk_table,fd,&c,sizeof(c),&n);
        (void)vfs_close(&v->disk_table,fd);
        if (e || n!=sizeof(c) || (c.magic!=CP_CAPTURE_MAGIC && c.magic!=CP_CAPTURE_MAGIC_V1) || port>=3) return CP_PRINTERS;
        uint32_t slot=c.printer[port];
        if (c.magic==CP_CAPTURE_MAGIC_V1 && slot>=8) return CP_PRINTERS;
        return slot<CP_PRINTERS ? slot : CP_PRINTERS;
    }
    return CP_PRINTERS;
}
/* The printer a DOS port's output goes to: a captured port's printer while it exists; else the first installed machine printer on
 * that port's native device; else the default of the merged list (the user's own choice while installed, the machine's, the
 * first printer). -ENODEV when no printer is installed (Windows lets the user delete every printer). */
static int print_default_printer(struct dosvm *v,unsigned port,uint32_t *printer)
{
    uint32_t captured=print_captured(v,port);
    struct print_scan machine,user;
    int e=print_config_saved(v,"C:\\WINDOWS\\SPOOL\\printers",port,&machine);
    if (e==-FS_ENOENT) {
        /* No machine list yet: libprint's default configuration is one text printer in slot 0. */
        memset(&machine,0,sizeof(machine));machine.header[0]=CP_CONFIG_MAGIC;machine.header[1]=1;machine.present=1;machine.route=-1;e=0;
    }
    if (e) return e;
    if (machine.header[0]!=CP_CONFIG_MAGIC || machine.header[1]!=1 || machine.header[2]>=CP_MACHINE_PRINTERS ||
        (!(machine.present&(1u<<machine.header[2])) && machine.present))
        return -EINVAL;
    char file[PRINT_PATH];print_queue(v,file,sizeof(file));
    size_t used=strlen(file);ksnprintf(file+used,sizeof(file)-used,"\\CONNECTIONS");
    int have_user=0;
    e=print_config_saved(v,file,port,&user);
    if (!e) {
        if (user.header[0]!=CP_USER_MAGIC || user.header[1]!=1 || (user.header[2]!=CP_NO_SLOT && user.header[2]>=CP_PRINTERS)) return -EINVAL;
        have_user=1;
    } else if (e!=-FS_ENOENT) return e;
    #define SLOT_PRESENT(slot) ((slot)<CP_MACHINE_PRINTERS ? (machine.present>>(slot))&1u : \
        (have_user && (slot)<CP_PRINTERS && ((user.present>>((slot)-CP_MACHINE_PRINTERS))&1u)))
    if (captured<CP_PRINTERS && SLOT_PRESENT(captured)) { *printer=captured;return 0; }   /* a captured port wins while its printer exists */
    if (machine.route>=0) { *printer=(uint32_t)machine.route;return 0; }
    if (have_user && user.header[2]<CP_PRINTERS && SLOT_PRESENT(user.header[2])) { *printer=user.header[2];return 0; }
    if (SLOT_PRESENT(machine.header[2])) { *printer=machine.header[2];return 0; }
    for (uint32_t slot=0;slot<CP_PRINTERS;slot++) if (SLOT_PRESENT(slot)) { *printer=slot;return 0; }
    #undef SLOT_PRESENT
    return -ENODEV;
}
static int print_publish(struct dosvm *v,struct dosvm_print_capture *p,unsigned port)
{
    struct cp_job job={.magic=CP_JOB_MAGIC,.version=1,.id=p->slot,
        .bytes=p->bytes,.page={612,792,0,36,36,36,36,1,0,0}};
    int e=print_default_printer(v,port,&job.printer);
    if (e) return e;
    size_t n=0;
    ksnprintf(job.title,sizeof(job.title),"DOS LPT%u VM %u",port+1,v->info.key.id);
    char temp[PRINT_PATH],path[PRINT_PATH];
    print_path(v,temp,sizeof(temp),p->slot,"\\job.tmp");
    print_path(v,path,sizeof(path),p->slot,"\\job");
    int fd=vfs_open(&v->disk_table,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_WRITE,0);
    if (fd<0) return px_error(fd);
    e=vfs_write(&v->disk_table,fd,&job,sizeof(job),&n);
    if (!e && n!=sizeof(job)) e=-FS_EIO;
    if (!e) e=vfs_commit(&v->disk_table,fd);
    int closed=vfs_close(&v->disk_table,fd);
    if (!e) e=closed;
    if (!e) e=vfs_rename(&v->disk_table,temp,path);
    if (e) return px_error(e);
    p->slot=p->bytes=0; p->finish=p->failed=p->owner_ready=false;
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
int dosvm_print_byte_port(struct dosvm *v,unsigned port,uint8_t byte)
{
    if(!v || v->info.state>=DOSVM_STOPPING)return -ENODEV;
    return dosvm_print_pending_byte(v,port,byte);
}
/* fx-bc-dos: bytes the guest queued before stop still reach the job. */
int dosvm_print_pending_byte(struct dosvm *v,unsigned port,uint8_t byte)
{
    if(!v || v->info.state==DOSVM_DEAD)return -ENODEV;
    if(port>=3 || !v->print_capture.enabled)return -ENODEV;
    struct dosvm_print_capture *p=port?&v->print_capture_extra[port-1]:&v->print_capture;
    if (!p->enabled) return -ENODEV;
    if (p->busy || p->finish || p->failed || p->used==sizeof(p->buffer)) return -EAGAIN;
    p->buffer[p->used++]=byte; p->last_byte=g_ticks;
    if (byte==12 || p->bytes+p->used==CP_MAX_BYTES) p->finish=true;
    return 0;
}
int dosvm_print_byte(struct dosvm *v,uint8_t byte){return dosvm_print_byte_port(v,0,byte);}
static int print_flush_port(struct dosvm *v,struct dosvm_print_capture *p,unsigned port,bool final)
{
    if (!p->enabled || (!p->used && !p->slot)) return 0;
    if (!v->table_ready) return -ENODEV;
    if (p->busy) return -EBUSY;
    p->busy=true;
    if (final) p->finish=true;
    int e=0;
    if (!p->opened && p->used) e=print_open(v,p,port);
    if (!e && p->used) {
        size_t n=0;
        e=vfs_write(&v->disk_table,p->fd,p->buffer,p->used,&n);
        if (n>p->used) n=0; /* a broken backend must not overrun capture state */
        p->bytes+=(uint32_t)n; p->used-=(unsigned)n;
        memmove(p->buffer,p->buffer+n,p->used);
        if (e) e=px_error(e);
        else if (p->used) e=-EIO;
    }
    if (!e && p->finish) {
        if (p->opened) {
            e=px_error(vfs_commit(&v->disk_table,p->fd));
            if (!e) {
                int closed=vfs_close(&v->disk_table,p->fd);
                /* VFS consumes the handle even if its final flush fails. */
                p->opened=false;
                e=px_error(closed);
            }
        }
        if (!e) e=print_publish(v,p,port);
        if (!e) print_ring(v);
    }
    p->failed=e!=0;
    if (e) p->retry_tick=g_ticks;
    p->busy=false;
    return e;
}
int dosvm_print_flush(struct dosvm *v,bool final)
{
    if(!v->print_capture.enabled)return 0;
    int result=0;
    /* fx-bc-dos: at shutdown drain the 16-entry ECP FIFO (up to 16*128 RLE
     * bytes per port) before the final publication; one turn moves 16 entries. */
    for(unsigned turn=0;turn<(final?129u:1u);turn++){
        if(dosvm_lpt_service)dosvm_lpt_service(v);
        bool pending=false;result=0;
        for(unsigned i=0;i<3;i++){
            struct dosvm_print_capture *p=i?&v->print_capture_extra[i-1]:&v->print_capture;
            bool queued=p->fifo_count && (p->ecr>>5)!=6;
            int e=print_flush_port(v,p,i,final && !queued);if(e && !result)result=e;
            if(queued)pending=true;
        }
        if(result || !pending)break;
        if(final && turn==128)result=-EAGAIN;
    }
    return result;
}
void dosvm_print_service(struct dosvm *v)
{
    if(!v->print_capture.enabled)return;
    if(dosvm_lpt_service)dosvm_lpt_service(v); /* queued ECP FIFO bytes first */
    for(unsigned i=0;i<3;i++){
        struct dosvm_print_capture *p=i?&v->print_capture_extra[i-1]:&v->print_capture;
        if(p->failed && g_ticks-p->retry_tick<1000)continue;
        unsigned mode=p->ecr>>5;
        if(!i && v->info.state<DOSVM_STOPPING && (p->ecr&0xc)==8 &&
           (mode==6 || (mode==3 && (p->control&0x20)))){
            bool reverse=mode==3 || ((v->audio.dma.ch[3].mode>>2)&3)==1,terminal=false;
            uint8_t block[16];unsigned available=mode==6?p->test_used:p->reverse_used;
            unsigned head=mode==6?p->test_read:p->reverse_read;
            unsigned size=mode==6?sizeof(p->test_fifo):sizeof(p->reverse);
            uint8_t *fifo=mode==6?p->test_fifo:p->reverse;
            int n=0;
            if(reverse && dosvm_dma_write){
                if(available>sizeof(block))available=sizeof(block);
                for(unsigned k=0;k<available;k++)block[k]=fifo[(head+k)%size];
                if(available)n=dosvm_dma_write(v,3,block,available,&terminal);
                if(n>0 && (unsigned)n<=available){
                    if(mode==6){p->test_read=(head+n)%size;p->test_used-=(unsigned)n;p->test_last=block[n-1];}
                    else{p->reverse_read=(head+n)%size;p->reverse_used-=(unsigned)n;}
                }
            }else if(!reverse && dosvm_dma_read){
                unsigned room=size-available;if(room>sizeof(block))room=sizeof(block);
                if(room)n=dosvm_dma_read(v,3,block,room,&terminal);
                if(n>0 && (unsigned)n<=room)for(int k=0;k<n;k++)p->test_fifo[(p->test_read+p->test_used++)%sizeof(p->test_fifo)]=block[k];
            }
            if(terminal){p->ecr|=4;if(dosvm_irq_raise)(void)dosvm_irq_raise(v->info.key,7);}
        }
        /* Forward ECP/FIFO DMA is serviced only at this preemptible monitor
         * boundary. The shared virtual 8237 performs checked guest-memory
         * reads and terminal-count/masking; page-ins remain its settle work.
         * Read only into available capture space, never consume a byte that
         * could subsequently be refused by spooler backpressure. */
        if(!i && v->info.state<DOSVM_STOPPING && dosvm_dma_read && (p->ecr&0x0c)==8 &&
           ((p->ecr>>5)==2 || (p->ecr>>5)==3) && !(p->control&0x20) &&
           !p->busy && !p->finish && !p->failed && !p->fifo_count && p->used<sizeof(p->buffer)){
            unsigned room=sizeof(p->buffer)-p->used;
            if(room>CP_MAX_BYTES-p->bytes-p->used)room=CP_MAX_BYTES-p->bytes-p->used;
            bool terminal=false;
            int n=room?dosvm_dma_read(v,3,p->buffer+p->used,room,&terminal):0;
            if(n>0 && (unsigned)n<=room){p->used+=(unsigned)n;p->last_byte=g_ticks;}
            else if(n<0)p->epp_timeout=true; /* fx-bc-dos: faulting guest DMA buffer */
            if(terminal){
                p->ecr|=4;p->finish=p->used || p->slot;
                if(dosvm_irq_raise)(void)dosvm_irq_raise(v->info.key,7);
            }
            if(p->bytes+p->used==CP_MAX_BYTES)p->finish=true;
        }
        bool aged=g_ticks-p->last_byte>=5000;
        if(p->finish || p->used==sizeof(p->buffer) ||
           (p->repeat && p->repeat>sizeof(p->buffer)-p->used) || ((p->used || p->slot) && aged))
            (void)print_flush_port(v,p,i,aged);
        if(dosvm_lpt_service_irq)dosvm_lpt_service_irq(v,i);
    }
}
