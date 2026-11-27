/* DOS sector adapter for DOSFSCK. GPL-2.0-or-later.
 * DPMI 0100/0101/0300 and FreeDOS INT21/7303/7305. Disk metadata is
 * never accessed through DOS's file cache; partial sectors are RMW. */
#include <dos.h>
#include <i86.h>
#include <io.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <limits.h>
#include <stddef.h>
#include "volume.h"
#ifndef O_ACCMODE
#define O_ACCMODE 3
#endif
#pragma pack(push,1)
struct rm_regs {
    uint32_t edi,esi,ebp,reserved,ebx,edx,ecx,eax;
    uint16_t flags,es,ds,fs,gs,ip,cs,sp,ss;
};
struct disk_packet { uint32_t sector;uint16_t count;uint32_t buffer; };
struct extended_space {
    uint16_t size,version;
    uint32_t sectors_per_cluster,bytes_per_sector,available_clusters,total_clusters;
    uint32_t available_data_sectors,total_data_sectors,available_units,total_units;
    uint8_t reserved[8];
};
#pragma pack(pop)
typedef char space_size_check[sizeof(struct extended_space)==44 ? 1 : -1];
typedef char space_sector_check[offsetof(struct extended_space,total_data_sectors)==24 ? 1 : -1];
static int drive=-1,handle=-1,writable,locked;
static unsigned segment,selector;
static uint32_t sectors;
static long long cursor;
static unsigned char *low;
static unsigned char exchange[1536];
static int real_interrupt_number(unsigned number,struct rm_regs *r)
{
    union REGS in,out;struct SREGS s;
    memset(&in,0,sizeof(in));segread(&s);s.es=s.ds;
    in.w.ax=0x300;in.w.bx=(uint16_t)number;in.w.cx=0;in.x.edi=(unsigned long)r;
    movedata(FP_SEG(exchange),FP_OFF(exchange),selector,0,sizeof(exchange));
    int386x(0x31,&in,&out,&s);
    movedata(selector,0,FP_SEG(exchange),FP_OFF(exchange),sizeof(exchange));
    if(out.x.cflag || (r->flags&1)) {errno=EIO;return -1;}return 0;
}
static int real_interrupt(struct rm_regs *r) {return real_interrupt_number(0x21,r);}
static void release_low(void)
{
    union REGS in,out;
    if(!selector)return;
    memset(&in,0,sizeof(in));in.w.ax=0x101;in.w.dx=(unsigned short)selector;
    int386(0x31,&in,&out);selector=segment=0;low=0;
}
static int alloc_low(void)
{
    union REGS in,out;
    memset(&in,0,sizeof(in));in.w.ax=0x100;in.w.bx=96;
    int386(0x31,&in,&out);
    if(out.x.cflag) {errno=ENOMEM;return -1;}
    segment=out.w.ax;selector=out.w.dx;low=exchange;
    memset(low,0,1536);return 0;
}
static int sector_io(uint32_t sector,int writing)
{
    struct disk_packet p;struct rm_regs r;
    if(sector>=sectors || (writing && !writable)) {errno=EACCES;return -1;}
    p.sector=sector;p.count=1;p.buffer=(uint32_t)segment<<16;
    memcpy(low+512,&p,sizeof(p));memset(&r,0,sizeof(r));
    r.eax=0x7305;r.ecx=0xffff;r.edx=(unsigned)drive+1;r.esi=writing?1:0;
    r.ds=(uint16_t)segment;r.ebx=512;
    return real_interrupt(&r);
}
int rescue_open(const char *path,int flags)
{
    struct rm_regs r;struct extended_space space;uint16_t total16,bytes;
    if(handle>=0 || selector) {errno=EBUSY;return -1;}
    cursor=0;locked=0;writable=(flags&O_ACCMODE)!=O_RDONLY;
    if(strlen(path)!=2 || path[1]!=':' || !isalpha((unsigned char)path[0])) {
        drive=-1;handle=open(path,flags|O_BINARY);return handle;
    }
    drive=toupper((unsigned char)path[0])-'A';
    if(alloc_low())return -1;
    /* This adapter qualifies the standalone unified FreeDOS environment.
     * Do not run raw repair inside an unrelated protected DOS session. */
    memset(&r,0,sizeof(r));r.eax=0x3000;
    if(real_interrupt(&r) || ((r.ebx>>8)&255)!=0xfd) {errno=ENOSYS;release_low();return -1;}
    memset(&r,0,sizeof(r));r.eax=0x1600;
    if(real_interrupt_number(0x2f,&r) || ((r.eax&255)!=0 && (r.eax&255)!=0x80)) {errno=EBUSY;release_low();return -1;}
    if(writable)for(unsigned fd=0;fd<3;fd++) {
        memset(&r,0,sizeof(r));r.eax=0x4400;r.ebx=fd;
        if(real_interrupt(&r) || (!(r.edx&128) && (r.edx&63)==(unsigned)drive)) {errno=EBUSY;release_low();return -1;}
    }
    /* FreeDOS flush() writes dirty buffers and invalidates clean buffers.
     * Do this before raw reads, not merely after committing changes. */
    memset(&r,0,sizeof(r));r.eax=0x0d;
    if(real_interrupt(&r)) {release_low();return -1;}
    low[1024]=(unsigned char)('A'+drive);low[1025]=':';low[1026]='\\';
    memset(&r,0,sizeof(r));r.eax=0x7303;r.ds=(uint16_t)segment;r.edx=1024;
    r.es=(uint16_t)segment;r.edi=1056;r.ecx=64;
    if(real_interrupt(&r)) {release_low();return -1;}
    memcpy(&space,low+1056,sizeof(space));
    if(space.size<sizeof(space) || space.bytes_per_sector!=512 || !space.total_clusters) {errno=EINVAL;release_low();return -1;}
    /*7303 total_data_sectors excludes FAT/reserved/root metadata. Recover the
     * complete logical volume extent from sector zero using the raw API. */
    sectors=0xffffffffUL;
    if(sector_io(0,0)) {release_low();return -1;}
    memcpy(&bytes,low+11,2);memcpy(&total16,low+19,2);memcpy(&sectors,low+32,4);
    if(total16)sectors=total16;
    if(bytes!=512 || !sectors || low[510]!=0x55 || low[511]!=0xaa) {errno=EINVAL;release_low();return -1;}
    /* FreeDOS may not implement Win9x volume locking. Unsupported is allowed
     * only after the positively identified standalone FreeDOS checks above;
     * all ownership/access refusals remain fatal. */
    memset(&r,0,sizeof(r));r.eax=0x440d;r.ebx=(unsigned)drive+1;r.ecx=0x484a;r.edx=0;
    if(real_interrupt(&r)) {
        if((r.eax&0xffff)!=1 && (r.eax&0xffff)!=0x7100) {release_low();return -1;}
    } else locked=1;
    handle=1000;return handle;
}
long long rescue_seek(int fd,long long offset,int whence)
{
    if(fd!=handle || whence!=SEEK_SET || offset<0) {errno=EINVAL;return -1;}
    if(drive<0)return _lseeki64(fd,offset,whence);
    if(offset>(long long)sectors*512) {errno=EIO;return -1;}
    cursor=offset;return offset;
}
static int transfer(void *buffer,unsigned size,int writing)
{
    unsigned done=0;unsigned char *p=buffer;
    if(size>0x7fffffffU || cursor<0 || cursor>(long long)sectors*512-size) {errno=EIO;return -1;}
    while(done<size) {
        uint32_t sector=(uint32_t)(cursor/512);unsigned at=(unsigned)(cursor%512),n=512-at;
        if(n>size-done)n=size-done;
        if(!writing || at || n!=512)if(sector_io(sector,0))return -1;
        if(writing) {memcpy(low+at,p+done,n);if(sector_io(sector,1))return -1;}
        else memcpy(p+done,low+at,n);
        done+=n;cursor+=n;
    }
    return (int)done;
}
int rescue_read(int fd,void *buffer,unsigned size)
{if(fd!=handle) {errno=EBADF;return -1;}return drive<0 ? read(fd,buffer,size) : transfer(buffer,size,0);}
int rescue_write(int fd,const void *buffer,unsigned size)
{if(fd!=handle || !writable) {errno=EACCES;return -1;}return drive<0 ? write(fd,buffer,size) : transfer((void *)buffer,size,1);}
int rescue_close(int fd)
{
    int error=0;struct rm_regs r;
    if(fd!=handle) {errno=EBADF;return -1;}
    if(drive<0) {if(writable && fsync(fd))error=-1;if(close(fd))error=-1;}
    else {
        memset(&r,0,sizeof(r));r.eax=0x0d;if(real_interrupt(&r))error=-1;
        if(locked) {
            memset(&r,0,sizeof(r));r.eax=0x440d;r.ebx=(unsigned)drive+1;r.ecx=0x486a;
            if(real_interrupt(&r))error=-1;
        }
        release_low();
    }
    handle=drive=-1;return error;
}
