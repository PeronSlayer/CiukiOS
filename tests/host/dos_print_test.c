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
#include "../../apps/libprint/owner.h"
volatile uint64_t g_ticks;
static struct dosvm vm;
static unsigned directory, active, position, fail_write, short_write, fail_commit, fail_rename;
static bool spool_dir, config_present, backup_present, temp_present;
static uint32_t config[3]={CP_CONFIG_MAGIC,1,2};
static uint32_t backup_config[3]={CP_CONFIG_MAGIC,1,3},temp_config[3]={CP_CONFIG_MAGIC,1,4};
static size_t temp_bytes;
static int config_port=-1;
static bool capture_present;static struct cp_capture capture_record; /* fx-netprint */
static bool config_empty, user_present;static struct cp_config_file user_record;       /* continuation 19: <queue>\CONNECTIONS */
/* The spool worker's doorbell: worker.lock\owner names its PID. */
static uint32_t owner_pid;
static struct process worker;
static unsigned rings, ring_signal;
static struct { bool reserved, published; unsigned size; uint8_t data[8192]; struct cp_job job; struct cp_owner owner; } slots[CP_JOBS+1];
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
    if (!strcmp(path,"C:\\WINDOWS\\SPOOL\\CAPTURE") || !strcmp(path,"C:\\WINDOWS\\SPOOL\\CAPTURE.BAK")) {
        assert(flags==VFS_READ);
        if (!capture_present || strstr(path,".BAK")) return -FS_ENOENT;
        for (unsigned fd=1;fd<16;fd++) if (!opened_fd[fd]) { opened_fd[fd]=true; file_at[fd]=0; file_slot[fd]=0; file_kind[fd]=7; active++; return (int)fd; }
        return -FS_ENOSPC;
    }
    if (!strncmp(path,"C:\\WINDOWS\\SPOOL\\CONNECTIONS",sizeof("C:\\WINDOWS\\SPOOL\\CONNECTIONS")-1)) {   /* the record, .bak and .tmp */
        assert(flags==VFS_READ);
        if (!user_present || strcmp(path,"C:\\WINDOWS\\SPOOL\\CONNECTIONS")) return -FS_ENOENT;
        for (unsigned fd=1;fd<16;fd++) if (!opened_fd[fd]) { opened_fd[fd]=true; file_at[fd]=0; file_slot[fd]=0; file_kind[fd]=8; active++; return (int)fd; }
        return -FS_ENOSPC;
    }
    unsigned cfg=!strcmp(path,"C:\\WINDOWS\\SPOOL\\printers") ? 2 :
        !strcmp(path,"C:\\WINDOWS\\SPOOL\\printers.bak") ? 3 :
        !strcmp(path,"C:\\WINDOWS\\SPOOL\\printers.tmp") ? 4 : 0;
    if ((cfg==2 && !config_present) || (cfg==3 && !backup_present) || (cfg==4 && !temp_present)) return -FS_ENOENT;
    for (unsigned fd=1;fd<16;fd++) if (!opened_fd[fd]) {
        opened_fd[fd]=true; file_at[fd]=0; file_slot[fd]=cfg ? 0 : path_slot(path);
        file_kind[fd]=cfg ? cfg : strstr(path,"job.tmp") ? 1 : strstr(path,"\\owner") ? 6 : 0;
        if ((flags&VFS_TRUNCATE) && file_kind[fd]==1) memset(&slots[file_slot[fd]].job,0,sizeof(struct cp_job));
        active++; return (int)fd;
    }
    return -FS_ENOSPC;
}
int vfs_seek(struct vfs_table *t,int fd,int64_t at,enum vfs_whence whence,uint64_t *out)
{ assert(t==&vm.disk_table && opened_fd[fd] && whence==VFS_SEEK_SET && at>=0); file_at[fd]=(unsigned)at; *out=(uint64_t)at; return 0; }
int vfs_read(struct vfs_table *t,int fd,void *p,size_t n,size_t *done)
{
    assert(t==&vm.disk_table && opened_fd[fd] && file_kind[fd]>=2);
    if (file_kind[fd]==7) {
        if (n>sizeof(capture_record)-file_at[fd]) n=sizeof(capture_record)-file_at[fd];
        memcpy(p,(const uint8_t *)&capture_record+file_at[fd],n); file_at[fd]+=(unsigned)n; *done=n; return 0;
    }
    if (file_kind[fd]==8) {
        if (n>sizeof(user_record)-file_at[fd]) n=sizeof(user_record)-file_at[fd];
        memcpy(p,(const uint8_t *)&user_record+file_at[fd],n); file_at[fd]+=(unsigned)n; *done=n; return 0;
    }
    if (file_kind[fd]==5) {
        assert(!file_at[fd] && n==sizeof(owner_pid));
        memcpy(p,&owner_pid,n); file_at[fd]+=(unsigned)n; *done=n; return 0;
    }
    size_t length=file_kind[fd]==4 ? temp_bytes : sizeof(struct cp_config_file);
    if (n>length-file_at[fd]) n=length-file_at[fd];
    struct cp_config_file record={0};
    const uint32_t *header=file_kind[fd]==2 ? config : file_kind[fd]==3 ? backup_config : temp_config;
    memcpy(&record,header,sizeof(config));
    if(header[2]<CP_MACHINE_PRINTERS && !config_empty)record.printers[header[2]].present=1;   /* libprint only writes a list whose default is installed */
    if(file_kind[fd]==2 && config_port>=0){record.printers[5].present=1;snprintf(record.printers[5].port,CP_PATH,"/dev/lpt%d",config_port);}
    memcpy(p,(const uint8_t *)&record+file_at[fd],n);
    file_at[fd]+=(unsigned)n; *done=n; return 0;
}
int vfs_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{
    assert(t==&vm.disk_table && opened_fd[fd]);
    *done=0;
    if (fail_write && file_kind[fd]!=6) { fail_write--; return -FS_EIO; }
    if (short_write && file_kind[fd]!=6) { short_write--; n=n>1 ? n/2 : 0; }
    unsigned id=file_slot[fd];
    if(file_kind[fd]==6){assert(n==sizeof(struct cp_owner));memcpy(&slots[id].owner,p,n);}
    else if (file_kind[fd]==1) { assert(n<=sizeof(struct cp_job)); memcpy(&slots[id].job,p,n); }
    else { assert(file_at[fd]+n<=sizeof(slots[id].data)); memcpy(slots[id].data+file_at[fd],p,n); slots[id].size=file_at[fd]+(unsigned)n; }
    file_at[fd]+=(unsigned)n; *done=n; if(file_kind[fd]!=6)position+=(unsigned)n; return 0;
}
int vfs_commit(struct vfs_table *t,int fd)
{ assert(t==&vm.disk_table && opened_fd[fd]); if (fail_commit && file_kind[fd]!=6) { fail_commit--; return -FS_EIO; } return 0; }
int vfs_close(struct vfs_table *t,int fd)
{ assert(t==&vm.disk_table && opened_fd[fd] && active); opened_fd[fd]=false; active--; return 0; }
int vfs_rename(struct vfs_table *t,const char *from,const char *to)
{
    assert(t==&vm.disk_table && strstr(from,"job.tmp") && strstr(to,"\\job"));
    if (fail_rename) { fail_rename--; return -FS_EIO; }
    unsigned id=path_slot(from); assert(!slots[id].published && slots[id].job.bytes==slots[id].size);
    slots[id].published=true; return 0;
}
int dosvm_write(struct dosvm *v,uint32_t at,const void *p,unsigned n)
{ assert(v==&vm && at+n<=sizeof(memory)); memcpy(memory+at,p,n); return 0; }
int dosvm_read(struct dosvm *v,uint32_t at,void *p,unsigned n)
{ assert(v==&vm && at+n<=sizeof(memory)); memcpy(p,memory+at,n); return 0; }
int dosvm_port_register(struct dosvm_key k,uint16_t first,uint16_t last,dosvm_port_handler fn,void *arg)
{ (void)last; assert(k.id==1 && arg==&vm); ports[(first&~0x400u)==0x378 ? 0 : (first&~0x400u)==0x278 ? 1 : 2]=fn; return 0; }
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
int dosvm_read_resident(struct dosvm *v,uint32_t at,void *p,unsigned n)
{ if (at>sizeof(memory) || n>sizeof(memory)-at) return -EFAULT; return dosvm_read(v,at,p,n); }
int dosvm_write_resident(struct dosvm *v,uint32_t at,const void *p,unsigned n){return dosvm_write(v,at,p,n);}
void dosvm_sb_record_state(struct dosvm *v,unsigned why,uint16_t port){(void)v;(void)why;(void)port;}
void dosvm_audio_record(struct dosvm *v,unsigned kind,uint32_t a,uint32_t b,uint32_t c){(void)v;(void)kind;(void)a;(void)b;(void)c;}
static unsigned dma_irq,irq_edges[16];
bool dosvm_irq_raise(struct dosvm_key key,unsigned irq){assert(key.id==1 && (irq==7 || irq==5));dma_irq++;irq_edges[irq]++;return 0;}
#include "../../src/kernel/vm/dosvm_dma.c"
#include "../../src/kernel/vm/dosvm_print.c"
#include "../../src/kernel/vm/dosvm_lpt.c"
static void reset(void)
{
    assert(!active); memset(&vm,0,sizeof(vm)); memset(slots,0,sizeof(slots)); memset(opened_fd,0,sizeof(opened_fd));
    vm.info.key=(struct dosvm_key){1,10}; vm.info.state=DOSVM_RUNNABLE; vm.table_ready=true;
    g_ticks=position=fail_write=short_write=fail_commit=fail_rename=rings=ring_signal=owner_pid=0;
    worker=(struct process){0}; worker.pid=43; worker.state=PROC_LIVE;
    config_empty=false;config_port=-1;spool_dir=config_present=backup_present=temp_present=capture_present=false; temp_bytes=sizeof(struct cp_config_file);user_present=false;memset(&user_record,0,sizeof(user_record));
    assert(!dosvm_lpt_init(&vm));dosvm_dma_init(&vm);dma_irq=0;memset(irq_edges,0,sizeof(irq_edges));
}
static unsigned bios(unsigned fn,unsigned byte)
{ struct v86_frame f={0}; f.tf.eax=0xaabb0000|(fn<<8)|byte; f.tf.eflags=0x247; assert(!dosvm_lpt_bios(&vm,&f)); assert((f.tf.eax&0xffff00ff)==(0xaabb0000|byte) && f.tf.eflags==0x247); return (f.tf.eax>>8)&255; }
static uint32_t port(unsigned reg,bool write,uint32_t b,unsigned width)
{ assert(!ports[0](&vm,(uint16_t)(0x378+reg),width,write,&b,&vm)); return b; }
static unsigned negotiated_byte(bool byte_mode)
{
    unsigned result=0,control=byte_mode?0x24:4;
    assert(!(port(1,false,0,1)&8));
    for(unsigned half=0;half<(byte_mode?1u:2u);half++){
        port(2,true,control|2,1);unsigned status=port(1,false,0,1);
        assert(!(status&0x40) && port(1,false,0,1)==status);
        if(byte_mode){result=port(0,false,0,1);assert(port(0,false,0,1)==result);}
        else result|=(((status>>3)&7)|((status&0x80)?0:8))<<(half*4);
        port(2,true,control,1);assert(port(1,false,0,1)&0x40);
    }
    return result;
}
/* fx-bc-dos coverage on the fx-bc-pr LPT model (FIFO/runs, wide EPP, Config B,
 * shutdown drain, independent LPT1-3 jobs). */
static unsigned bios_at(unsigned slot,unsigned fn,unsigned byte)
{ struct v86_frame f={0}; f.tf.edx=slot; f.tf.eax=(fn<<8)|byte; assert(!dosvm_lpt_bios(&vm,&f)); return (f.tf.eax>>8)&255; }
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
    port_at(1,0x402,true,0xe0); assert(port_at(1,0x401,false,0)==0x00); /* fx-sbirq5: IRQ 5 is the Sound Blaster's; LPT2 is not routed */
    port_at(0,0x402,true,0xc0); /* FIFO loopback must not print */
    for (unsigned i=0;i<16;i++) port_at(0,0x400,true,i);
    assert((port_at(0,0x402,false,0)&3)==2 && !vm.print_capture.used);
    for (unsigned i=0;i<16;i++) assert(port_at(0,0x400,false,0)==i);
    assert((port_at(0,0x402,false,0)&3)==1);
    port_at(0,0x402,true,0x60); /* ECP */
    port_at(0,0,true,127); /* RLE: 128 copies of the next byte */
    port_at(0,0x400,true,'X');
    vm.info.state=DOSVM_STOPPING; /* flush retained bytes, reject new input */
    assert(dosvm_print_byte_port(&vm,0,'!')==-ENODEV);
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
    dosvm_print_service(&vm); /* pr: DMA3 at the monitor boundary; TC ends the job */
    assert(!dosvm_print_flush(&vm,true) && slots[1].published && slots[1].size==4 && !memcmp(slots[1].data,"DMA3",4));
    assert(dma->masked && (vm.audio.dma.status[0]&8) && (port_at(0,0x402,false,0)&4));
    assert(!dosvm_print_flush(&vm,true) && !slots[2].reserved && !active); /* no TC replay */
    reset();
    dma=&vm.audio.dma.ch[3]; dma->address=0xffff; dma->count=0; dma->mode=0x4b; dma->masked=false;
    port_at(0,0x402,true,0x68); dosvm_print_service(&vm);
    assert(vm.print_capture.epp_timeout && !vm.print_capture.used && !slots[1].reserved);
    puts("PASS fx-bc ECP DMA3: real virtual 8237 transfers, terminal count/mask, no replay, invalid guest address isolated");
    reset();
    port_at(0,0x402,true,0x44);assert(!irq_edges[7]); /* service masked */
    port_at(0,0x402,true,0x40);assert(irq_edges[7]==1 && (port_at(0,0x402,false,0)&4));
    for(unsigned i=0;i<10;i++)dosvm_lpt_service(&vm);
    assert(irq_edges[7]==1); /* no polling interrupt storm */
    port_at(0,0x402,true,0x40);assert(irq_edges[7]==2);
    port_at(1,0x402,true,0x40);assert(!irq_edges[5] && (port_at(1,0x402,false,0)&4)); /* LPT2: service flag, no IRQ 5 */
    port_at(0,0x402,true,0x00);port_at(0,0,true,'i');port_at(0,2,true,0x1d);
    assert(irq_edges[7]==3);port_at(0,2,true,0x1d);assert(irq_edges[7]==3);
    /* SPP (ECR mode 0) ignores the direction bit: the data register reads
     * back its latch. A reverse-direction ECP FIFO write is never printed. */
    port_at(0,2,true,0x2c);assert(port_at(0,0,false,0)=='i');
    port_at(0,0x402,true,0x60);port_at(0,0x400,true,'!');
    assert(!vm.print_capture.fifo_count && !dosvm_print_flush(&vm,true) && slots[1].size==1 && slots[1].data[0]=='i');
    puts("PASS fx-bc printer IRQ: ECR service arm/latch/threshold, no storm, LPT1 IRQ7 and an unrouted LPT2 (IRQ 5 stays the Sound Blaster's), SPP ACK edge and reverse isolation");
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
    multiple_ports();
    setvbuf(stdout,0,_IONBF,0);
    reset(); uint16_t b; memcpy(&b,memory+0x408,2); assert(b==0x378);
    assert(bios(0,'A')==0x90 && bios(0,12)==0x90); dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].size==2 && !memcmp(slots[1].data,"A\f",2));
    assert(slots[1].job.magic==CP_JOB_MAGIC && !slots[1].job.offset && !slots[1].job.completed && slots[1].job.printer==0 && slots[1].job.page.width==612);
    config_present=true; assert(bios(0,'B')==0x90); g_ticks=4999; dosvm_print_service(&vm); assert(!slots[2].reserved);
    g_ticks=5000; dosvm_print_service(&vm); assert(slots[2].published && slots[2].job.printer==2 && !active);
    puts("PASS BIOS shared RAW queue, BDA/AL/FLAGS, FF, idle deadline and configured default printer");
    reset();
    for(unsigned i=0;i<3;i++){
        const uint16_t bases[]={0x378,0x278,0x3bc};uint16_t base;memcpy(&base,memory+0x408+i*2,2);assert(base==bases[i]);
        struct v86_frame f={0};f.tf.edx=i;f.tf.eax='A'+i;assert(!dosvm_lpt_bios(&vm,&f) && (f.tf.eax>>8)==0x90);
        uint32_t byte='a'+i;
        if(i<2)assert(!ports[i](&vm,bases[i]+4,1,true,&byte,&vm));
        else{assert(!ports[i](&vm,bases[i],1,true,&byte,&vm));byte=0x0d;assert(!ports[i](&vm,bases[i]+2,1,true,&byte,&vm));}
        byte=0x60;assert(!ports[i](&vm,bases[i]+0x402,1,true,&byte,&vm));
        byte=12;assert(!ports[i](&vm,bases[i]+0x400,1,true,&byte,&vm));
    }
    dosvm_print_service(&vm);
    for(unsigned i=0;i<3;i++)assert(slots[i+1].published && slots[i+1].size==3 && slots[i+1].data[0]=='A'+i && slots[i+1].data[1]=='a'+i && slots[i+1].data[2]==12);
    reset();uint32_t value=0xc0;assert(!ports[0](&vm,0x77a,1,true,&value,&vm));
    for(unsigned i=0;i<16;i++){value=i;assert(!ports[0](&vm,0x778,1,true,&value,&vm));}
    value=0;assert(!ports[0](&vm,0x77a,1,false,&value,&vm) && (value&3)==2);
    for(unsigned i=0;i<16;i++){value=0;assert(!ports[0](&vm,0x778,1,false,&value,&vm) && value==i);}
    assert(!vm.print_capture.used && !vm.print_capture.slot); /* probe data never prints */
    value=0;assert(!ports[0](&vm,0x778,1,false,&value,&vm) && value==15);
    reset();assert(!dosvm_print_byte(&vm,12));value=0x60;assert(!ports[0](&vm,0x77a,1,true,&value,&vm));
    /* The spooler is finishing a job: forward bytes wait in the 16-entry ECP
     * FIFO (fx-bc-dos), so ECR reports full only when that FIFO is full. */
    value=0;assert(!ports[0](&vm,0x77a,1,false,&value,&vm) && (value&3)==1);
    for(unsigned i=0;i<16;i++){value='a'+i;assert(!ports[0](&vm,0x778,1,true,&value,&vm));}
    value=0;assert(!ports[0](&vm,0x77a,1,false,&value,&vm) && (value&3)==2 && vm.print_capture.fifo_count==16);
    value='x';assert(!ports[0](&vm,0x37c,1,true,&value,&vm));value=0;assert(!ports[0](&vm,0x379,1,false,&value,&vm) && (value&1));
    value=1;assert(!ports[0](&vm,0x379,1,true,&value,&vm));value=0;assert(!ports[0](&vm,0x379,1,false,&value,&vm) && !(value&1));
    reset();config_present=true;config_port=1;
    assert(!dosvm_print_byte_port(&vm,1,'P') && !dosvm_print_byte_port(&vm,1,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==5 && strstr(slots[1].job.title,"LPT2"));
    /* fx-netprint Capture Printer Port: a captured LPT1 goes to its (network)
     * printer instead of the default; a capture naming a removed printer
     * falls back to the ordinary route. */
    reset();config_present=true;config_port=7;capture_present=true;
    capture_record=(struct cp_capture){CP_CAPTURE_MAGIC,{5,CP_PRINTERS,CP_PRINTERS}};
    assert(!dosvm_print_byte_port(&vm,0,'C') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==5 && slots[1].owner.printer==5 && strstr(slots[1].job.title,"LPT1"));
    reset();config_present=true;capture_present=true;
    capture_record=(struct cp_capture){CP_CAPTURE_MAGIC,{6,CP_PRINTERS,CP_PRINTERS}};
    assert(!dosvm_print_byte_port(&vm,0,'D') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==2);
    puts("PASS Capture Printer Port: captured LPT1 routes to its printer; a stale capture uses the default");
    /* fx-pointprint continuation 19: the owner's connections join the machine list, the earlier capture record keeps its meaning,
     * and a machine without any printer has nowhere to send DOS output (Windows lets the user delete every printer). */
    reset();config_present=true;user_present=true;user_record=(struct cp_config_file){.magic=CP_USER_MAGIC,.version=1,.default_printer=CP_MACHINE_PRINTERS+1};
    user_record.printers[1].present=1;user_record.printers[3].present=1;     /* the user's slots 9 and 11 */
    assert(!dosvm_print_byte_port(&vm,0,'U') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==9 && slots[1].owner.printer==9);                   /* the user's own default */
    reset();config_present=true;user_present=true;user_record=(struct cp_config_file){.magic=CP_USER_MAGIC,.version=1,.default_printer=CP_NO_SLOT};user_record.printers[3].present=1;
    assert(!dosvm_print_byte_port(&vm,0,'M') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==2);                                                 /* no choice: the machine default */
    reset();config_present=true;user_present=true;capture_present=true;user_record=(struct cp_config_file){.magic=CP_USER_MAGIC,.version=1,.default_printer=CP_NO_SLOT};user_record.printers[3].present=1;
    capture_record=(struct cp_capture){CP_CAPTURE_MAGIC,{CP_MACHINE_PRINTERS+3,CP_PRINTERS,CP_PRINTERS}};
    assert(!dosvm_print_byte_port(&vm,0,'K') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==11);                                                /* a captured connection of the user */
    reset();config_present=true;user_present=true;capture_present=true;   /* a capture of a connection that was removed */user_record=(struct cp_config_file){.magic=CP_USER_MAGIC,.version=1,.default_printer=CP_NO_SLOT};user_record.printers[3].present=1;
    capture_record=(struct cp_capture){CP_CAPTURE_MAGIC,{CP_MACHINE_PRINTERS+4,CP_PRINTERS,CP_PRINTERS}};
    assert(!dosvm_print_byte_port(&vm,0,'R') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==2);                                                 /* falls back to the default */
    reset();config_present=true;capture_present=true;capture_record=(struct cp_capture){CP_CAPTURE_MAGIC_V1,{5,8,6}};config_port=1;
    assert(!dosvm_print_byte_port(&vm,0,'V') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==5);                                                 /* an earlier record: slot 5 of the machine list */
    reset();config_present=true;capture_present=true;capture_record=(struct cp_capture){CP_CAPTURE_MAGIC_V1,{8,8,8}};
    assert(!dosvm_print_byte_port(&vm,0,'W') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].job.printer==2);                                                 /* its 8 means "no printer", not user slot 0 */
    /* no printer installed anywhere: the capture is not published and keeps retrying (the port reports busy to the guest) */
    reset();config_present=true;config_empty=true;
    assert(!dosvm_print_byte_port(&vm,0,'N') && !dosvm_print_byte_port(&vm,0,12));dosvm_print_service(&vm);
    assert(!slots[1].published && vm.print_capture.failed);
    config_empty=false;
    puts("PASS user connections: the user's default, a captured connection, removed capture, earlier capture record, no printer installed");
    puts("PASS LPT1/2/3 independent BIOS/EPP/ECP PIO streams and isolated FIFO test mode");
    reset();memcpy(memory+0x700,"DMA\f",4);
    vm.audio.dma.ch[3]=(struct dosvm_dma_channel){.address=0x700,.count=3,.mode=0x4b,.masked=true};
    value=0x68;assert(!ports[0](&vm,0x77a,1,true,&value,&vm));dosvm_print_service(&vm);assert(!slots[1].reserved);
    vm.audio.dma.ch[3].masked=false;dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].size==4 && !memcmp(slots[1].data,"DMA\f",4));
    assert(dma_irq==1 && vm.audio.dma.ch[3].masked && (vm.print_capture.ecr&4));
    dosvm_print_service(&vm);assert(dma_irq==1 && !slots[2].reserved);
    puts("PASS virtual ECP DMA3 checked memory, masked backpressure, terminal count, IRQ7 and no repeated block");
    reset();value=0x60;assert(!ports[0](&vm,0x77a,1,true,&value,&vm));
    assert(dma_irq==1 && (vm.print_capture.ecr&4));
    value=0x60;assert(!ports[0](&vm,0x77a,1,true,&value,&vm));assert(dma_irq==2);
    value=0x81;assert(!ports[0](&vm,0x378,1,true,&value,&vm));
    assert(!(port(1,false,0,1)&8)); /* unsupported logical channel reports peripheral fault */
    value=0x80;assert(!ports[0](&vm,0x378,1,true,&value,&vm));
    value=127;assert(!ports[0](&vm,0x378,1,true,&value,&vm));
    value='R';assert(!ports[0](&vm,0x778,1,true,&value,&vm));
    assert(vm.print_capture.used==128);for(unsigned i=0;i<128;i++)assert(vm.print_capture.buffer[i]=='R');
    value=12;assert(!ports[0](&vm,0x778,1,true,&value,&vm));dosvm_print_service(&vm);
    assert(slots[1].published && slots[1].size==129 && slots[1].data[128]==12);
    puts("PASS ECP address/RLE commands stay out of RAW data; channel faults and latched PIO interrupts");
    reset();assert(!dosvm_lpt_receive(&vm,0,127,true) && !dosvm_lpt_receive(&vm,0,0x5a,false));
    assert(dosvm_lpt_receive(&vm,0,1,false)==-EAGAIN);
    port(2,true,0x2c,1);port(0x402,true,0x60,1);assert(dma_irq==1);
    for(unsigned i=0;i<128;i++)assert(port(0x400,false,0,1)==0x5a);
    assert(port(0x402,false,0,1)&1);assert(port(4,false,0,1)==255 && (port(1,false,0,1)&1));
    assert(!vm.print_capture.used && !slots[1].reserved);
    reset();port(0,true,0x14,1);port(2,true,6,1);assert(port(1,false,0,1)==0x38);
    port(2,true,7,1);port(2,true,4,1);assert(port(1,false,0,1)==0xf8);
    port(2,true,0x2c,1);port(0x402,true,0x60,1);
    unsigned size=port(0x400,false,0,1)*256+port(0x400,false,0,1);char device[128]={0};assert(size>2 && size<128);
    for(unsigned i=0;i<size-2;i++)device[i]=(char)port(0x400,false,0,1);
    assert(strstr(device,"MFG:CiukiOS;") && !vm.print_capture.used && !slots[1].reserved);
    puts("PASS reverse ECP RLE/FIFO, empty EPP timeout and IEEE1284 Device ID negotiation without spooling replies");
    for(unsigned byte_mode=0;byte_mode<2;byte_mode++){
        reset();port(0,true,4+byte_mode,1);port(2,true,6,1);assert(port(1,false,0,1)==0x38);
        port(2,true,7,1);port(2,true,4,1);assert(!(port(1,false,0,1)&8));
        if(byte_mode){port(0x402,true,0x20,1);port(2,true,0x24,1);}
        size=negotiated_byte(byte_mode)*256+negotiated_byte(byte_mode);assert(size>2 && size<sizeof(device));
        memset(device,0,sizeof(device));for(unsigned i=0;i<size-2;i++)device[i]=(char)negotiated_byte(byte_mode);
        assert(strstr(device,"MFG:CiukiOS;") && (port(1,false,0,1)&8));
        assert(!vm.print_capture.used && !slots[1].reserved && !vm.print_capture.reverse_used);
        port(2,true,0x0c,1);assert(!(port(1,false,0,1)&0x40));assert(port(1,false,0,1)&0x40);
        vm.print_capture.enabled=false;assert(dosvm_lpt_receive(&vm,0,'x',false)==-ENODEV);
    }
    puts("PASS IEEE1284 nibble/byte Device ID handshakes, stable reads, exhaustion and termination without print data");
    reset();for(unsigned i=0;i<4;i++)assert(!dosvm_lpt_receive(&vm,0,(uint8_t)('a'+i),false));
    vm.audio.dma.ch[3]=(struct dosvm_dma_channel){.address=0x700,.count=3,.mode=0x47};
    port(2,true,0x2c,1);port(0x402,true,0x68,1);dosvm_print_service(&vm);
    assert(!memcmp(memory+0x700,"abcd",4) && !vm.print_capture.reverse_used && vm.audio.dma.ch[3].masked && dma_irq==1);
    assert(!slots[1].reserved);
    reset();memcpy(memory+0x700,"test",4);vm.audio.dma.ch[3]=(struct dosvm_dma_channel){.address=0x700,.count=3,.mode=0x4b};
    port(0x402,true,0xc8,1);dosvm_print_service(&vm);assert(vm.print_capture.test_used==4 && dma_irq==1);
    for(unsigned i=0;i<4;i++)assert(port(0x400,false,0,1)==(unsigned)"test"[i]);assert(!slots[1].reserved);
    puts("PASS checked reverse virtual DMA and test FIFO DMA; TC/IRQ once, no physical DMA or test-data output");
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
    short_write=1; assert(dosvm_print_flush(&vm,true)==-EIO && !slots[1].published && !active);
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
