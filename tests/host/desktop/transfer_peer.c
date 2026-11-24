/* SPDX-License-Identifier: MIT
 * Host-only tty adapter. All wire parsing and generation is production code.
 * stderr is diagnostic; stdin/stdout carry only the selected wire protocol. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/serial/transfer.h"
#include "../../../apps/serial/xmodem.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct disk { FILE *file; uint32_t resumed; };
static int read_file(void *ctx,uint8_t *p,size_t n)
{
    FILE *f=((struct disk *)ctx)->file;size_t got=fread(p,1,n,f);
    return ferror(f) ? -1 : (int)got;
}
static int write_file(void *ctx,const uint8_t *p,size_t n)
{
    FILE *f=((struct disk *)ctx)->file;
    return fwrite(p,1,n,f)==n && !fflush(f) ? 0 : -1;
}
static int seek_file(void *ctx,uint32_t at)
{
    fprintf(stderr,"seek=%u\n",at);
    return fseek(((struct disk *)ctx)->file,(long)at,SEEK_SET);
}
static int begin_file(void *ctx,const char *name,uint32_t size,int known)
{
    (void)name;(void)size;(void)known;FILE *f=((struct disk *)ctx)->file;
    return ftruncate(fileno(f),0) || fseek(f,0,SEEK_SET) ? -1 : 0;
}
static int resume_file(void *ctx,const char *name,uint32_t size,uint32_t mtime,uint32_t *at)
{
    (void)name;(void)mtime;struct disk *d=ctx;struct stat st;
    if(fstat(fileno(d->file),&st) || st.st_size<0)return -1;
    *at=(uint64_t)st.st_size<=size ? (uint32_t)st.st_size : 0;
    if(!*at && ftruncate(fileno(d->file),0))return -1;
    d->resumed=*at;fprintf(stderr,"resume=%u\n",*at);
    return fseek(d->file,(long)*at,SEEK_SET);
}
static uint64_t now_ms(void)
{
    struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))abort();
    return (uint64_t)ts.tv_sec*1000+(unsigned long)ts.tv_nsec/1000000;
}
static int send_bytes(const uint8_t *p,size_t n)
{
    while(n) { ssize_t sent=write(STDOUT_FILENO,p,n);if(sent<0 && errno==EINTR)continue;
        if(sent<=0)return -1;p+=sent;n-=(size_t)sent; }
    return 0;
}
int main(int argc,char **argv)
{
    if(argc!=4)return 2;
    int sending=!strcmp(argv[2],"send"),xmode=argv[1][0]=='x';
    int protocol=!strcmp(argv[1],"z") ? TRANSFER_ZMODEM : !strcmp(argv[1],"zcr") ? TRANSFER_ZMODEM_CR :
        !strcmp(argv[1],"y") ? TRANSFER_YMODEM : !strcmp(argv[1],"yg") ? TRANSFER_YMODEMG : TRANSFER_KERMIT;
    struct disk disk={0};
    disk.file=fopen(argv[3],sending ? "rb" : protocol==TRANSFER_ZMODEM_CR && !xmode ? "r+b" : "w+b");
    if(!disk.file && !sending)disk.file=fopen(argv[3],"w+b");
    if(!disk.file)return 2;
    struct stat st;if(fstat(fileno(disk.file),&st) || st.st_size<0 || (uint64_t)st.st_size>UINT32_MAX) { fclose(disk.file);return 2; }
    struct transfer transfer;struct xmodem xm;
    if(xmode) {
        struct xmodem_io io={read_file,write_file,&disk};
        if(sending)xmodem_send_init(&xm,&io,!strcmp(argv[1],"x1"));
        else xmodem_receive_init(&xm,&io,strcmp(argv[1],"xsum")!=0);
    } else {
        struct transfer_io io={read_file,write_file,seek_file,&disk};
        if(transfer_init(&transfer,protocol,sending,&io,"peer.bin",(uint32_t)st.st_size)) { fclose(disk.file);return 2; }
        transfer.mtime=(uint32_t)st.st_mtime;
        struct transfer_batch_io batch={.begin=begin_file,.resume=resume_file,.ctx=&disk};
        transfer_set_batch(&transfer,&batch);
    }
    uint64_t previous=now_ms(),deadline=previous+60000;int result=1;
    for(;;) {
        uint8_t bytes[4096];size_t n;
        while((n=xmode ? xmodem_take(&xm,bytes,sizeof(bytes)) : transfer_take(&transfer,bytes,sizeof(bytes))))
            if(send_bytes(bytes,n))goto done;
        if(xmode ? xmodem_finished(&xm) : transfer.state) {
            result=xmode ? xm.state!=XM_DONE : transfer.state!=1;break;
        }
        struct pollfd fd={STDIN_FILENO,POLLIN,0};int ready=poll(&fd,1,10);
        if(ready<0 && errno!=EINTR)break;
        if(ready>0 && (fd.revents&POLLIN)) {
            ssize_t got=read(STDIN_FILENO,bytes,sizeof(bytes));if(got<=0)break;
            size_t at=0;
            while(at<(size_t)got) {
                size_t used=xmode ? xmodem_input(&xm,bytes+at,(size_t)got-at) : transfer_input(&transfer,bytes+at,(size_t)got-at);
                at+=used;
                uint8_t out[4096];size_t sent;
                while((sent=xmode ? xmodem_take(&xm,out,sizeof(out)) : transfer_take(&transfer,out,sizeof(out))))
                    if(send_bytes(out,sent))goto done;
                if(!used || (xmode ? xmodem_finished(&xm) : transfer.state))break;
            }
        } else if(ready>0 && (fd.revents&(POLLERR|POLLHUP|POLLNVAL)))break;
        uint64_t current=now_ms();unsigned elapsed=(unsigned)(current-previous);previous=current;
        if(current>=deadline)break;
        if(xmode)xmodem_tick(&xm,elapsed);else transfer_tick(&transfer,elapsed);
    }
done:
    fprintf(stderr,"state=%d position=%llu resumed=%u %s\n",xmode ? xm.state : transfer.state,
        (unsigned long long)(xmode ? xm.bytes : transfer.position),disk.resumed,xmode ? xm.message : transfer.message);
    if(fclose(disk.file))result=1;
    return result;
}
