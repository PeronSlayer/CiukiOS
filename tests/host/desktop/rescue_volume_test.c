/* Production DOSFSCK sector adapter against an authored DPMI/DOS peer.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
static int model_open(const char *,int);
static int model_close(int);
static int model_read(int,void *,unsigned);
static int model_write(int,const void *,unsigned);
static int model_commit(int);
#define open model_open
#define close model_close
#define read model_read
#define write model_write
#define fsync model_commit
#include "../../../third_party/dosfsck/port/volume.c"
#undef open
#undef close
#undef read
#undef write
#undef fsync
#define DOS_SEGMENT 0x2345u
#define DOS_SELECTOR 0x89u
#define VOLUME_SECTORS 123456u
static unsigned char conventional[1536];
static unsigned allocations,releases,copies_to,copies_from,reads,writes,flushes,locks,unlocks;
static unsigned fail_alloc,fail_dpmi,fail_dos,lock_error,unlock_error,invalid_space;
static unsigned dos_oem=0xfd,windows_mode,redirect_target,dirty_cache;
static unsigned disk_active,file_active,file_short,file_commit_error,file_closed,file_commits;
static uint32_t changed_sector=UINT32_MAX;
static unsigned char changed_bytes[512];
static long long file_position;
static void le16(unsigned char *p,unsigned v){p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);}
static void le32(unsigned char *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(v>>(8*i));}
static unsigned char pattern(uint32_t sector,unsigned byte){return (unsigned char)(sector*7+byte*3);}
static void sector_bytes(uint32_t sector,unsigned char out[512])
{
    if(sector==changed_sector){memcpy(out,changed_bytes,512);return;}
    for(unsigned i=0;i<512;i++)out[i]=pattern(sector,i);
    if(!sector){
        memset(out,0,512);le16(out+11,512);out[13]=8;le16(out+14,32);out[16]=2;
        le32(out+32,VOLUME_SECTORS);le32(out+36,128);le32(out+44,2);
        le16(out+48,1);le16(out+50,6);out[510]=0x55;out[511]=0xaa;
    }
}
void segread(struct SREGS *s){memset(s,0,sizeof(*s));s->ds=0x77;s->ss=0x77;}
void movedata(unsigned from,uintptr_t at,unsigned to,uintptr_t dest,unsigned n)
{
    assert(n==1536);
    if(from==0x77 && to==DOS_SELECTOR){assert(!dest);memcpy(conventional,(const void *)at,n);copies_to++;}
    else {assert(from==DOS_SELECTOR && to==0x77 && !at);memcpy((void *)dest,conventional,n);copies_from++;}
}
int int386(int interrupt,const union REGS *in,union REGS *out)
{
    assert(interrupt==0x31);memset(out,0,sizeof(*out));
    if(in->w.ax==0x100){assert(in->w.bx==96 && !disk_active);if(fail_alloc){fail_alloc--;out->x.cflag=1;return 0;}allocations++;disk_active=1;dirty_cache=1;out->w.ax=DOS_SEGMENT;out->w.dx=DOS_SELECTOR;}
    else {assert(in->w.ax==0x101 && in->w.dx==DOS_SELECTOR && disk_active);disk_active=0;releases++;}
    return 0;
}
int int386x(int interrupt,const union REGS *in,union REGS *out,struct SREGS *s)
{
    assert(interrupt==0x31 && in->w.ax==0x300 && (in->w.bx==0x21 || in->w.bx==0x2f) && !in->w.cx && s->es==0x77 && disk_active);
    memset(out,0,sizeof(*out));struct rm_regs *r=(void *)in->x.edi;
    if(fail_dpmi){fail_dpmi--;out->x.cflag=1;return 0;}
    if(fail_dos){fail_dos--;r->flags=1;r->eax=5;return 0;}
    r->flags=0;
    if(in->w.bx==0x2f){assert(r->eax==0x1600);r->eax=windows_mode;return 0;}
    switch(r->eax){
    case 0x3000:r->ebx=dos_oem<<8;return 0;
    case 0x4400:assert(r->ebx<3);r->edx=redirect_target && r->ebx==1?2:128;return 0;
    case 0x7303:
        assert(r->ds==DOS_SEGMENT && r->es==DOS_SEGMENT && r->edx==1024 && r->edi==1056 && r->ecx>=44);
        assert(!strcmp((const char *)conventional+1024,"C:\\"));
        memset(conventional+1056,0,44);le16(conventional+1056,invalid_space?2:44);
        le32(conventional+1060,8);le32(conventional+1064,512);
        /* FreeDOS reports allocation-data sectors here, not BPB TotSec. */
        le32(conventional+1072,15000);le32(conventional+1080,120000);le32(conventional+1088,15000);return 0;
    case 0x7305:{
        assert(!dirty_cache);
        assert(r->ecx==0xffff && r->edx==3 && r->ds==DOS_SEGMENT && r->ebx==512);
        struct disk_packet packet;memcpy(&packet,conventional+512,sizeof(packet));
        assert(packet.count==1 && packet.buffer==(DOS_SEGMENT<<16) && packet.sector<VOLUME_SECTORS);
        if(r->esi&1){assert(r->esi==1);writes++;changed_sector=packet.sector;memcpy(changed_bytes,conventional,512);}
        else {assert(!r->esi);reads++;sector_bytes(packet.sector,conventional);}return 0;}
    case 0x440d:
        assert((r->ebx&255)==3);
        if(r->ecx==0x484a){locks++;if(lock_error){r->flags=1;r->eax=lock_error;}return 0;}
        assert(r->ecx==0x486a);unlocks++;if(unlock_error){r->flags=1;r->eax=unlock_error;}return 0;
    case 0x0d:flushes++;dirty_cache=0;return 0;
    default:assert(!"unexpected DOS request");return 0;
    }
}
static int model_open(const char *path,int flags){assert(!strcmp(path,"disk.img") && flags&O_BINARY);assert(!file_active);file_active=1;file_position=0;return 17;}
static int model_close(int fd){assert(fd==17 && file_active);file_active=0;file_closed++;return 0;}
static int model_read(int fd,void *p,unsigned n){assert(fd==17 && file_active);unsigned got=file_short && n?n-1:n;memset(p,0x61,got);return (int)got;}
static int model_write(int fd,const void *p,unsigned n){assert(fd==17 && file_active && p);return (int)(file_short && n?n-1:n);}
long long _lseeki64(int fd,long long at,int whence){assert(fd==17 && file_active && whence==SEEK_SET);file_position=at;return at;}
static int model_commit(int fd){assert(fd==17 && file_active);file_commits++;return file_commit_error?-1:0;}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);unsigned char data[16],before[512];
    int fd=rescue_open("C:",O_RDONLY);assert(fd==1000 && disk_active);
    assert(rescue_seek(fd,(long long)(VOLUME_SECTORS-1)*512+508,SEEK_SET)>=0);
    assert(rescue_read(fd,data,4)==4 && data[0]==pattern(VOLUME_SECTORS-1,508));
    unsigned old_reads=reads;assert(rescue_read(fd,data,1)==-1 && reads==old_reads);
    assert(rescue_read(fd,data,0)==0);
    assert(rescue_write(fd,data,1)==-1 && !writes);
    assert(!rescue_close(fd) && !disk_active && allocations==releases);
    fd=rescue_open("C:",O_RDWR);assert(fd==1000);
    sector_bytes(2,before);assert(rescue_seek(fd,2*512+5,SEEK_SET)==2*512+5);
    const unsigned char patch[]={0x91,0x92,0x93};old_reads=reads;
    assert(rescue_write(fd,patch,sizeof(patch))==3 && reads==old_reads+1 && writes==1);
    assert(!memcmp(changed_bytes,before,5) && !memcmp(changed_bytes+5,patch,3) && !memcmp(changed_bytes+8,before+8,504));
    assert(rescue_seek(fd,1020,SEEK_SET)==1020 && rescue_read(fd,data,12)==12);
    for(unsigned i=0;i<12;i++)assert(data[i]==(i<4?pattern(1,508+i):changed_bytes[i-4]));
    fail_dpmi=1;assert(rescue_read(fd,data,1)==-1);
    fail_dos=1;assert(rescue_write(fd,patch,3)==-1);
    assert(!rescue_close(fd) && !disk_active && allocations==releases);
    unsigned freed=releases;lock_error=5;assert(rescue_open("C:",O_RDWR)==-1 && !disk_active && releases==freed+1);lock_error=0;
    dos_oem=0xff;assert(rescue_open("C:",O_RDWR)==-1 && !disk_active);dos_oem=0xfd;
    windows_mode=4;assert(rescue_open("C:",O_RDWR)==-1 && !disk_active);windows_mode=0;
    redirect_target=1;old_reads=reads;assert(rescue_open("C:",O_RDWR)==-1 && !disk_active && reads==old_reads);redirect_target=0;
    unsigned old_unlocks=unlocks;lock_error=1;fd=rescue_open("C:",O_RDWR);assert(fd==1000);
    assert(!rescue_close(fd) && unlocks==old_unlocks && !disk_active);lock_error=0;
    fail_alloc=1;assert(rescue_open("C:",O_RDWR)==-1 && !disk_active);
    invalid_space=1;assert(rescue_open("C:",O_RDONLY)==-1 && !disk_active);invalid_space=0;
    fd=rescue_open("C:",O_RDWR);assert(fd==1000);unlock_error=5;
    assert(rescue_close(fd)==-1 && !disk_active);unlock_error=0;
    fd=rescue_open("disk.img",O_RDWR);assert(fd==17 && !disk_active);
    assert(rescue_seek(fd,0x100000123LL,SEEK_SET)==0x100000123LL && file_position==0x100000123LL);
    file_short=1;assert(rescue_read(fd,data,8)==7 && rescue_write(fd,data,8)==7);file_short=0;
    assert(!rescue_close(fd) && file_closed==1 && file_commits==1);
    fd=rescue_open("disk.img",O_RDONLY);assert(fd==17);assert(!rescue_close(fd) && file_commits==1);
    fd=rescue_open("disk.img",O_RDWR);assert(fd==17);file_commit_error=1;
    assert(rescue_close(fd)==-1 && !file_active);
    assert(copies_to==copies_from && copies_to && locks && unlocks && flushes && allocations==releases);
    puts("PASS production DOS rescue volume adapter: DPMI selectors/real-mode packets, raw BPB extent, EOF/read-only, cross-sector RMW, carry errors, ownership/teardown and file-backed short I/O");
}
