/* Independent VFS/parallel-cable fixture for production DOS RAW capture.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/lpt.h>
#include <ciuki/process.h>
#include <ciuki/signal.h>
#include "../../src/kernel/vm/dosvm_internal.h"
#include "../../apps/libprint/print.h"
volatile uint64_t g_ticks;
static struct dosvm vm;
static unsigned directory, active, position, fail_write, short_write, fail_commit, fail_rename;
static bool spool_dir, config_present, backup_present, temp_present;
static uint32_t config[3]={CP_CONFIG_MAGIC,1,2};
static uint32_t backup_config[3]={CP_CONFIG_MAGIC,1,3},temp_config[3]={CP_CONFIG_MAGIC,1,4};
static size_t temp_bytes;
/* The spool worker's doorbell: worker.lock\owner names its PID. */
static uint32_t owner_pid;
static struct process worker;
static unsigned rings, ring_signal;
static unsigned irq_edges[16];
bool dosvm_irq_raise(struct dosvm_key key,unsigned irq)
{ assert(key.id==vm.info.key.id && irq<16);irq_edges[irq]++;return true; }
static struct { bool reserved, published, captured, capture_backup, capture_temp;
    unsigned size; uint8_t data[8192]; struct cp_job job, capture, capture_bak; } slots[CP_JOBS+1];
static unsigned file_slot[16], file_kind[16], file_at[16];
static bool opened_fd[16];
static uint8_t memory[4096];
static dosvm_port_handler ports[3];
int ksnprintf(char *b,size_t n,const char *f,...)
{ va_list a; va_start(a,f); int r=vsnprintf(b,n,f,a); va_end(a); return r; }
int px_error(int e) { return e; }
static unsigned path_slot(const char *p)
{ unsigned n=0; assert(sscanf(p,"C:\\WINDOWS\\SPOOL\\j%u",&n)==1 && n && n<=CP_JOBS); return n; }
int vfs_mkdir(struct vfs_table *t,const char *path,uint8_t attr)
{
    assert(t==&vm.disk_table && !attr);
    if (!strcmp(path,"C:\\WINDOWS\\SPOOL")) { if (spool_dir) return -FS_EEXIST; spool_dir=true; return 0; }
    directory=path_slot(path);
    if (slots[directory].reserved) return -FS_EEXIST;
    slots[directory].reserved=true; return 0;
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{
    assert(t==&vm.disk_table && !attr); (void)share;
    if (!strcmp(path,"C:\\WINDOWS\\SPOOL\\worker.lock\\owner")) {
        assert(flags==VFS_READ);
        if (!owner_pid) return -FS_ENOENT;
        for (unsigned fd=1;fd<16;fd++) if (!opened_fd[fd]) {
            opened_fd[fd]=true; file_at[fd]=0; file_slot[fd]=0; file_kind[fd]=5; active++; return (int)fd;
        }
        return -FS_ENOSPC;
    }
    unsigned cfg=!strcmp(path,"C:\\WINDOWS\\SPOOL\\printers") ? 2 :
        !strcmp(path,"C:\\WINDOWS\\SPOOL\\printers.bak") ? 3 :
        !strcmp(path,"C:\\WINDOWS\\SPOOL\\printers.tmp") ? 4 : 0;
    if ((cfg==2 && !config_present) || (cfg==3 && !backup_present) || (cfg==4 && !temp_present)) return -FS_ENOENT;
    for (unsigned fd=1;fd<16;fd++) if (!opened_fd[fd]) {
        opened_fd[fd]=true; file_at[fd]=0; file_slot[fd]=cfg ? 0 : path_slot(path);
        file_kind[fd]=cfg ? cfg : strstr(path,"job.tmp") ? 1 : strstr(path,"capture.tmp") ? 6 : 0;
        if(!cfg && !file_kind[fd])assert(share==VFS_DENY_ALL);
        if (flags&VFS_TRUNCATE) {
            if(file_kind[fd]==6){memset(&slots[file_slot[fd]].capture,0,sizeof(struct cp_job));slots[file_slot[fd]].capture_temp=true;}
            else memset(&slots[file_slot[fd]].job,0,sizeof(struct cp_job));
        }
        active++; return (int)fd;
    }
    return -FS_ENOSPC;
}
int vfs_seek(struct vfs_table *t,int fd,int64_t at,enum vfs_whence whence,uint64_t *out)
{ assert(t==&vm.disk_table && opened_fd[fd] && whence==VFS_SEEK_SET && at>=0); file_at[fd]=(unsigned)at; *out=(uint64_t)at; return 0; }
int vfs_read(struct vfs_table *t,int fd,void *p,size_t n,size_t *done)
{
    assert(t==&vm.disk_table && opened_fd[fd] && file_kind[fd]>=2);
    if (file_kind[fd]==5) {
        assert(!file_at[fd] && n==sizeof(owner_pid));
        memcpy(p,&owner_pid,n); file_at[fd]+=(unsigned)n; *done=n; return 0;
    }
    size_t length=file_kind[fd]==4 ? temp_bytes : sizeof(struct cp_config);
    if (n>length-file_at[fd]) n=length-file_at[fd];
    memset(p,0,n);
    const uint32_t *header=file_kind[fd]==2 ? config : file_kind[fd]==3 ? backup_config : temp_config;
    if (file_at[fd]<sizeof(config)) {
        size_t take=sizeof(config)-file_at[fd]; if (take>n) take=n;
        memcpy(p,(const uint8_t *)header+file_at[fd],take);
    }
    file_at[fd]+=(unsigned)n; *done=n; return 0;
}
int vfs_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{
    assert(t==&vm.disk_table && opened_fd[fd]);
    *done=0;
    if (fail_write) { fail_write--; return -FS_EIO; }
    if (short_write) { short_write--; n=n>1 ? n/2 : 0; }
    unsigned id=file_slot[fd];
    if (file_kind[fd]==1 || file_kind[fd]==6) { assert(n<=sizeof(struct cp_job)); memcpy(file_kind[fd]==1 ? &slots[id].job : &slots[id].capture,p,n); }
    else { assert(file_at[fd]+n<=sizeof(slots[id].data)); memcpy(slots[id].data+file_at[fd],p,n); slots[id].size=file_at[fd]+(unsigned)n; }
    file_at[fd]+=(unsigned)n; *done=n; position+=(unsigned)n; return 0;
}
int vfs_commit(struct vfs_table *t,int fd)
{ assert(t==&vm.disk_table && opened_fd[fd]); if (fail_commit) { fail_commit--; return -FS_EIO; } return 0; }
int vfs_close(struct vfs_table *t,int fd)
{ assert(t==&vm.disk_table && opened_fd[fd] && active); opened_fd[fd]=false; active--; return 0; }
int vfs_rename(struct vfs_table *t,const char *from,const char *to)
{
    assert(t==&vm.disk_table);
    if (fail_rename) { fail_rename--; return -FS_EIO; }
    unsigned id=path_slot(from);
    if(strstr(from,"capture")){
        if(strstr(to,"capture.bak")){
            if(!slots[id].captured)return -FS_ENOENT;
            slots[id].capture_bak=slots[id].capture;slots[id].capture_backup=true;slots[id].captured=false;
        }else {assert(slots[id].capture_temp);slots[id].capture_temp=false;slots[id].captured=true;}
        return 0;
    }
    assert(strstr(from,"job.tmp") && strstr(to,"\\job") && !slots[id].published && slots[id].job.bytes==slots[id].size);
    slots[id].published=true; return 0;
}
int vfs_delete(struct vfs_table *t,const char *path)
{
    assert(t==&vm.disk_table);unsigned id=path_slot(path);
    assert(strstr(path,"capture.bak"));
    if(!slots[id].capture_backup)return -FS_ENOENT;
    slots[id].capture_backup=false;return 0;
}
int dosvm_write(struct dosvm *v,uint32_t at,const void *p,unsigned n)
{ assert(v==&vm && at+n<=sizeof(memory)); memcpy(memory+at,p,n); return 0; }
int dosvm_read(struct dosvm *v,uint32_t at,void *p,unsigned n)
{ assert(v==&vm && at+n<=sizeof(memory)); memcpy(p,memory+at,n); return 0; }
int dosvm_read_resident(struct dosvm *v,uint32_t at,void *p,unsigned n)
{ if (at>sizeof(memory) || n>sizeof(memory)-at) return -EFAULT; return dosvm_read(v,at,p,n); }
void dosvm_audio_record(struct dosvm *v,unsigned kind,uint32_t a,uint32_t b,uint32_t c)
{ (void)v; (void)kind; (void)a; (void)b; (void)c; }
void dosvm_sb_record_state(struct dosvm *v,unsigned why,uint16_t port)
{ (void)v; (void)why; (void)port; }
int dosvm_port_register(struct dosvm_key k,uint16_t first,uint16_t last,dosvm_port_handler fn,void *arg)
{ (void)last; assert(k.id==1 && arg==&vm); ports[(first&0x3ff)==0x378 ? 0 : (first&0x3ff)==0x278 ? 1 : 2]=fn; return 0; }
bool lpt_snapshot(unsigned n,struct ciuki_lpt_status *s,const char **why)
{ (void)n; (void)s; (void)why; return false; }
int lpt_open(unsigned n,uint32_t id,uint32_t gen,bool raw,uint32_t *out)
{ (void)n; (void)id; (void)gen; (void)raw; (void)out; assert(!"capture requested hardware lease"); return -ENODEV; }
void lpt_close(unsigned n,uint32_t gen) { (void)n; (void)gen; assert(!"unexpected physical close"); }
int lpt_raw_io(unsigned n,uint32_t gen,unsigned reg,bool write,uint8_t *p)
{ (void)n; (void)gen; (void)reg; (void)write; (void)p; return -ENODEV; }
int lpt_transfer(unsigned n,uint32_t gen,void *p,unsigned bytes,bool write,bool nonblock,bool (*cancel)(void *),void *arg)
{ (void)n; (void)gen; (void)p; (void)bytes; (void)write; (void)nonblock; (void)cancel; (void)arg; return -ENODEV; }
int lpt_control(unsigned n,uint32_t gen,uint32_t op,void *p,unsigned bytes,bool write)
{ (void)n; (void)gen; (void)op; (void)p; (void)bytes; (void)write; return -ENODEV; }
struct process *proc_find(uint32_t pid) { return pid==worker.pid ? &worker : 0; }
void proc_signal_post(struct process *p,struct proc_thread *t,uint32_t signo,uint32_t sender)
{ assert(p==&worker && !t && !sender); rings++; ring_signal=signo; }
#include "../../src/kernel/vm/dosvm_print.c"
#include "../../src/kernel/vm/dosvm_lpt.c"
#include "../../src/kernel/vm/dosvm_dma.c"
static void reset(void)
{
    assert(!active); memset(&vm,0,sizeof(vm)); memset(slots,0,sizeof(slots)); memset(opened_fd,0,sizeof(opened_fd));
    vm.info.key=(struct dosvm_key){1,10}; vm.info.state=DOSVM_RUNNABLE; vm.table_ready=true;
    memset(irq_edges,0,sizeof(irq_edges));
    g_ticks=position=fail_write=short_write=fail_commit=fail_rename=rings=ring_signal=owner_pid=0;
    worker=(struct process){0}; worker.pid=43; worker.state=PROC_LIVE;
    spool_dir=config_present=backup_present=temp_present=false; temp_bytes=sizeof(struct cp_config);
    assert(!dosvm_lpt_init(&vm));
}
static unsigned bios(unsigned fn,unsigned byte)
{ struct v86_frame f={0}; f.tf.eax=0xaabb0000|(fn<<8)|byte; f.tf.eflags=0x247; assert(!dosvm_lpt_bios(&vm,&f)); assert((f.tf.eax&0xffff00ff)==(0xaabb0000|byte) && f.tf.eflags==0x247); return (f.tf.eax>>8)&255; }
static unsigned bios_at(unsigned slot,unsigned fn,unsigned byte)
{ struct v86_frame f={0}; f.tf.edx=slot; f.tf.eax=(fn<<8)|byte; assert(!dosvm_lpt_bios(&vm,&f)); return (f.tf.eax>>8)&255; }
static uint32_t port(unsigned reg,bool write,uint32_t b,unsigned width)
{ assert(!ports[0](&vm,(uint16_t)(0x378+reg),width,write,&b,&vm)); return b; }
static uint32_t port_at(unsigned slot,unsigned reg,bool write,uint32_t b)
{ static const uint16_t base[]={0x378,0x278,0x3bc}; assert(!ports[slot](&vm,(uint16_t)(base[slot]+reg),1,write,&b,&vm)); return b; }
static void enhanced_ports(void)
{
    reset();
    port_at(0,3,true,0x20); assert(port_at(0,3,false,0)==0x20);
    port_at(0,4,true,'E'); port_at(0,4,true,'P'); port_at(0,4,true,'P');
    port(4,true,0x45444957,4); /* EPP OUTSD emits W I D E */
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].size==7 && !memcmp(slots[1].data,"EPPWIDE",7));
    reset();
    port_at(0,0x402,true,0xe0); assert(port_at(0,0x400,false,0)==0x10 && port_at(0,0x401,false,0)==0x0b);
    port_at(1,0x402,true,0xe0); assert(port_at(1,0x401,false,0)==0x38);
    port_at(0,0x402,true,0xc0); /* FIFO loopback must not print */
    for (unsigned i=0;i<16;i++) port_at(0,0x400,true,i);
    assert((port_at(0,0x402,false,0)&3)==2 && !vm.print_capture.used);
    for (unsigned i=0;i<16;i++) assert(port_at(0,0x400,false,0)==i);
    assert((port_at(0,0x402,false,0)&3)==1);
    port_at(0,0x402,true,0x60); /* ECP */
    port_at(0,0,true,127); /* RLE: 128 copies of the next byte */
    port_at(0,0x400,true,'X');
    vm.info.state=DOSVM_STOPPING; /* flush retained bytes, reject new input */
    assert(dosvm_print_port_byte(&vm,0,'!')==-ENODEV);
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].size==128);
    for (unsigned i=0;i<128;i++) assert(slots[1].data[i]=='X');
    reset();
    port_at(1,0x402,true,0x40); /* parallel FIFO on LPT2 */
    port_at(1,0x400,true,'2');
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].data[0]=='2' && strstr(slots[1].job.title,"LPT2"));
    assert(!active);
    puts("PASS fx-bc EPP/ECP capture: address/data, config and 16-byte test FIFO, ECR empty/full, 128-byte RLE, LPT2 FIFO, shutdown drain");
    reset(); vm.print_capture.failed=true;
    port_at(0,0x402,true,0x40);
    for (unsigned i=0;i<16;i++) port_at(0,0x400,true,'a'+i);
    assert((port_at(0,0x402,false,0)&3)==2 && !vm.print_capture.used);
    port_at(0,4,true,'!'); assert(port_at(0,1,false,0)&1); /* full timeout */
    port_at(0,1,true,1); assert(!(port_at(0,1,false,0)&1));
    vm.print_capture.failed=false;
    assert(!dosvm_print_flush(&vm,true) && slots[1].size==16 && !memcmp(slots[1].data,"abcdefghijklmnop",16));
    puts("PASS fx-bc ECP backpressure: bounded FIFO survives spool refusal, full/timeout/reset and exact retry bytes");
    reset();
    memcpy(memory+0xc00,"DMA3",4);
    dosvm_dma_init(&vm);
    struct dosvm_dma_channel *dma=&vm.audio.dma.ch[3];
    dma->base_address=dma->address=0xc00; dma->base_count=dma->count=3;
    dma->mode=0x4b; dma->masked=false;
    port_at(0,0x402,true,0x68); /* ECP DMA enabled */
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].size==4 && !memcmp(slots[1].data,"DMA3",4));
    assert(dma->masked && (vm.audio.dma.status[0]&8) && vm.print_capture.dma_terminal && (port_at(0,0x402,false,0)&4));
    assert(!dosvm_print_flush(&vm,true) && !slots[2].reserved && !active); /* no TC replay */
    reset();
    dma=&vm.audio.dma.ch[3]; dma->address=0xffff; dma->count=0; dma->mode=0x4b; dma->masked=false;
    port_at(0,0x402,true,0x68); dosvm_lpt_service(&vm);
    assert(vm.print_capture.epp_timeout && !vm.print_capture.used && !slots[1].reserved);
    puts("PASS fx-bc ECP DMA3: real virtual 8237 transfers, terminal count/mask, no replay, invalid guest address isolated");
    reset();
    port_at(0,0x402,true,0x44);assert(!irq_edges[7]); /* service masked */
    port_at(0,0x402,true,0x40);assert(irq_edges[7]==1 && (port_at(0,0x402,false,0)&4));
    for(unsigned i=0;i<10;i++)dosvm_lpt_service(&vm);
    assert(irq_edges[7]==1); /* no polling interrupt storm */
    port_at(0,0x402,true,0x40);assert(irq_edges[7]==2);
    port_at(1,0x402,true,0x40);assert(irq_edges[5]==1);
    port_at(0,0x402,true,0x00);port_at(0,0,true,'i');port_at(0,2,true,0x1d);
    assert(irq_edges[7]==3);port_at(0,2,true,0x1d);assert(irq_edges[7]==3);
    /* A RAW printer supplies no reverse bytes. Never feed stale output
     * back into the guest, and never print a reverse FIFO write. */
    port_at(0,2,true,0x2c);assert(port_at(0,0,false,0)==0xff);
    port_at(0,0x402,true,0x60);port_at(0,0x400,true,'!');
    assert(!vm.print_capture.fifo_count && !dosvm_print_flush(&vm,true) && slots[1].size==1 && slots[1].data[0]=='i');
    puts("PASS fx-bc printer IRQ: ECR service arm/latch/threshold, no storm, separate LPT1/2 IRQs, SPP ACK edge and reverse isolation");
}
static void multiple_ports(void)
{
    reset();
    uint16_t bases[3],equipment;
    memcpy(bases,memory+0x408,sizeof(bases)); memcpy(&equipment,memory+0x410,2);
    assert(bases[0]==0x378 && bases[1]==0x278 && bases[2]==0x3bc && (equipment&0xc000)==0xc000);
    /* Distinct BIOS streams and an SPP stream. FF on one port must not
     * publish, block or append another port's incomplete job. */
    assert(bios_at(1,0,'2')==0x90 && bios_at(2,0,'3')==0x90);
    port_at(0,0,true,'1'); port_at(0,2,true,13);
    assert(bios_at(1,0,12)==0x90); dosvm_print_service(&vm);
    assert(slots[1].published && !memcmp(slots[1].data,"2\f",2) && strstr(slots[1].job.title,"LPT2"));
    assert(!slots[2].reserved && bios_at(2,2,0)==0x90);
    assert(bios_at(2,0,12)==0x90); fail_write=1; dosvm_print_service(&vm);
    assert(!slots[2].published && bios_at(2,2,0)==1);
    assert(bios_at(0,0,12)==0x90); dosvm_print_service(&vm);
    assert(slots[3].published && !memcmp(slots[3].data,"1\f",2) && strstr(slots[3].job.title,"LPT1"));
    g_ticks=1000; dosvm_print_service(&vm);
    assert(slots[2].published && !memcmp(slots[2].data,"3\f",2) && strstr(slots[2].job.title,"LPT3"));
    assert(!active);
    /* Shutdown retries every port even if the first port fails. */
    assert(bios_at(0,0,'a')==0x90 && bios_at(1,0,'b')==0x90 && bios_at(2,0,'c')==0x90);
    vm.info.state=DOSVM_STOPPING; fail_write=1;
    assert(dosvm_print_flush(&vm,true)==-FS_EIO);
    assert(slots[5].published && slots[5].data[0]=='b' && slots[6].published && slots[6].data[0]=='c');
    assert(!slots[4].published && !dosvm_print_flush(&vm,true) && slots[4].published && slots[4].data[0]=='a' && !active);
    /* Strobes and ACKs are private to each port, including LPT3's shorter
     * SPP register extent. A wide cycle still captures no extra byte. */
    reset();
    for (unsigned i=0;i<3;i++) {
        port_at(i,0,true,'A'+i); port_at(i,2,true,13); port_at(i,2,true,13);
        assert(port_at(i,1,false,0)==0x98 && port_at(i,1,false,0)==0xd8);
    }
    assert(!dosvm_print_flush(&vm,true) && !active);
    for (unsigned i=0;i<3;i++) assert(slots[i+1].size==1 && slots[i+1].data[0]=='A'+i);
    puts("PASS fx-bc LPT1/2/3 independent BIOS/SPP jobs, ACK, BDA, FF, failure isolation and shutdown retry");
}
int main(void)
{
    enhanced_ports();
    setvbuf(stdout,0,_IONBF,0);
    multiple_ports();
    reset(); uint16_t b; memcpy(&b,memory+0x408,2); assert(b==0x378);
    assert(bios(0,'A')==0x90 && bios(0,12)==0x90); dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].size==2 && !memcmp(slots[1].data,"A\f",2));
    assert(slots[1].job.magic==CP_JOB_MAGIC && !slots[1].job.offset && !slots[1].job.completed && slots[1].job.printer==0 && slots[1].job.page.width==612);
    config_present=true; assert(bios(0,'B')==0x90); g_ticks=4999; dosvm_print_service(&vm); assert(!slots[2].reserved);
    g_ticks=5000; dosvm_print_service(&vm); assert(slots[2].published && slots[2].job.printer==2 && !active);
    puts("PASS BIOS shared RAW queue, BDA/AL/FLAGS, FF, idle deadline and configured default printer");
    reset(); backup_present=true; assert(!dosvm_print_byte(&vm,'b') && !dosvm_print_flush(&vm,true));
    assert(slots[1].published && slots[1].job.printer==3 && !active);
    temp_present=true; assert(!dosvm_print_byte(&vm,'t') && !dosvm_print_flush(&vm,true));
    assert(slots[2].published && slots[2].job.printer==4 && !active);
    temp_bytes=sizeof(config); assert(!dosvm_print_byte(&vm,'s') && !dosvm_print_flush(&vm,true));
    assert(slots[3].published && slots[3].job.printer==3 && !active);
    backup_present=false; temp_bytes=sizeof(struct cp_config);
    assert(!dosvm_print_byte(&vm,'u') && !dosvm_print_flush(&vm,true));
    assert(slots[4].published && slots[4].job.printer==0 && !active);
    puts("PASS default config replacement: complete backup, complete proved temporary, partial temporary rejection, unproved temporary ignored");
    reset(); port(0,true,'C',1); assert(!vm.print_capture.used); port(2,true,13,1); port(2,true,13,1);
    assert(vm.print_capture.used==1 && vm.print_capture.buffer[0]=='C'); assert(port(1,false,0,1)==0x98 && port(1,false,0,1)==0xd8);
    assert(port(0,false,0,1)=='C' && port(2,false,0,1)==13);
    port(0,true,'D',2); assert(vm.print_capture.used==1);
    port(2,true,12,1); port(0,true,12,1); port(2,true,13,1); dosvm_print_service(&vm);
    assert(slots[1].published && !memcmp(slots[1].data,"C\f",2));
    puts("PASS SPP byte latch, single strobe, ACK, status/register reads and unsplit wide cycles");
    reset(); for (unsigned i=0;i<512;i++) assert(!dosvm_print_byte(&vm,'x'));
    assert(dosvm_print_byte(&vm,'y')==-EAGAIN && bios(2,0)==1);
    g_ticks=5000; short_write=1; assert(dosvm_print_flush(&vm,false)==-EIO && vm.print_capture.used==256 && vm.print_capture.bytes==256);
    unsigned before=position; dosvm_print_service(&vm); assert(position==before);
    assert(!dosvm_print_flush(&vm,false) && vm.print_capture.bytes==512 && !vm.print_capture.used);
    assert(!dosvm_print_byte(&vm,'y')); fail_commit=1;
    assert(dosvm_print_flush(&vm,true)==-FS_EIO && !slots[1].published && vm.print_capture.opened);
    fail_rename=1; assert(dosvm_print_flush(&vm,true)==-FS_EIO && !slots[1].published);
    assert(dosvm_print_byte(&vm,'z')==-EAGAIN && !dosvm_print_flush(&vm,true));
    assert(slots[1].published && slots[1].size==513 && slots[1].data[512]=='y' && !active);
    for (unsigned i=0;i<512;i++) assert(slots[1].data[i]=='x');
    puts("PASS backpressure, short-write continuation, commit/publication failure retain and exact retry");
    reset(); assert(!dosvm_print_byte(&vm,'Z')); vm.info.state=DOSVM_STOPPING;
    assert(dosvm_print_byte(&vm,'Q')==-ENODEV); fail_write=1; assert(dosvm_print_flush(&vm,true)==-FS_EIO);
    assert(vm.print_capture.used==1 && !slots[1].published && !dosvm_print_flush(&vm,true));
    assert(slots[1].published && slots[1].size==1 && slots[1].data[0]=='Z' && !active);
    reset(); assert(!dosvm_print_byte(&vm,'M') && !dosvm_print_flush(&vm,false));
    short_write=1; assert(dosvm_print_flush(&vm,true)==-EIO && !slots[1].published && active==1);
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].job.bytes==1 && !active);
    reset(); assert(!dosvm_print_byte(&vm,'R')); g_ticks=5000; fail_write=1; dosvm_print_service(&vm);
    assert(vm.print_capture.failed && vm.print_capture.used==1 && !slots[1].published);
    g_ticks=5999; dosvm_print_service(&vm); assert(!slots[1].published && vm.print_capture.used==1);
    g_ticks=6000; dosvm_print_service(&vm); assert(slots[1].published && slots[1].data[0]=='R' && !active);
    reset(); for (unsigned i=1;i<=CP_JOBS;i++) slots[i].reserved=true;
    assert(!dosvm_print_byte(&vm,'S') && dosvm_print_flush(&vm,true)==-ENOSPC && vm.print_capture.used==1);
    slots[7].reserved=false; assert(!dosvm_print_flush(&vm,true) && slots[7].published && !active);
    puts("PASS stopping VM retains last byte, recoverable queue-full, no hardware lease or handle leaks");
    /* Doorbell: every publication rings the worker once (SIGCHLD); no worker,
     * a dead owner or a failed publication rings nothing. */
    reset(); assert(!dosvm_print_byte(&vm,'1') && !dosvm_print_flush(&vm,true) && slots[1].published && !rings && !active);
    owner_pid=43; assert(!dosvm_print_byte(&vm,'2') && !dosvm_print_flush(&vm,true) && slots[2].published);
    assert(rings==1 && ring_signal==SIGCHLD && !active);
    assert(!dosvm_print_byte(&vm,'3')); fail_rename=1; assert(dosvm_print_flush(&vm,true)==-FS_EIO && rings==1);
    assert(!dosvm_print_flush(&vm,true) && slots[3].published && rings==2);
    worker.state=PROC_STOPPING; assert(!dosvm_print_byte(&vm,'4') && !dosvm_print_flush(&vm,true) && slots[4].published && rings==2);
    owner_pid=44; worker.state=PROC_LIVE; assert(!dosvm_print_byte(&vm,'5') && !dosvm_print_flush(&vm,true) && rings==2 && !active);
    puts("PASS published DOS job rings the spool worker once; no owner, dead or unknown owner and failed publication ring nothing");
    return 0;
}
