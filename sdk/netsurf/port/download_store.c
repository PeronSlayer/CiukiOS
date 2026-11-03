/* SPDX-License-Identifier: MIT */
#include "download_store.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#if defined(__ciuki__) && !defined(CIUKI_HOST)
#include <ciuki/media.h>
#else
#include <sys/statvfs.h>
#endif
#define DOWNLOAD_MAX (256u*1024u*1024u)
#define DISK_RESERVE (1024u*1024u)
/* Query the actual destination filesystem. Never use a counting upper bound. */
static int disk_room(const char *path,size_t bytes)
{
    uint64_t free_bytes;
#if defined(__ciuki__) && !defined(CIUKI_HOST)
    unsigned drive='C';
    if(!strncmp(path,"/mnt/",5)) {
        unsigned letter=(unsigned char)path[5];if(letter>='a' && letter<='z')letter-=32;
        if(letter>='A' && letter<='Z' && (!path[6] || path[6]=='/'))drive=letter;
    }
    struct ciuki_media_space space={.version=CIUKI_MEDIA_VERSION,.size=sizeof(space),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);if(fd<0)return -1;
    int result=ciuki_devctl(fd,MEDIA_GET_SPACE,&space,sizeof(space)),error=errno;close(fd);
    if(result) { errno=error;return -1; }
    if(space.flags&CIUKI_MEDIA_SPACE_COUNTING) { errno=EAGAIN;return -1; }
    free_bytes=(uint64_t)space.free_clusters*space.cluster_bytes;
#else
    struct statvfs space;if(statvfs(path,&space))return -1;
    free_bytes=space.f_frsize && space.f_bavail>UINT64_MAX/space.f_frsize?UINT64_MAX:(uint64_t)space.f_bavail*space.f_frsize;
#endif
    if(free_bytes<DISK_RESERVE || bytes>free_bytes-DISK_RESERVE) { errno=ENOSPC;return -1; }
    return 0;
}
void ciuki_download_discard(struct ciuki_download_store *s)
{
    if(s->fd>=0)close(s->fd);
    if(s->temporary[0])unlink(s->temporary);
    s->fd=-1;s->temporary[0]=0;s->complete=0;
}
int ciuki_download_begin(struct ciuki_download_store *s,const char *directory,const char *suggested)
{
    *s=(struct ciuki_download_store){.fd=-1};
    s->quota=DOWNLOAD_MAX;
    const char *quota=getenv("CIUKI_DOWNLOAD_QUOTA_BYTES");
    if(quota) {
        size_t value=0;
        for(const char *p=quota;*p;p++) {
            if(*p<'0' || *p>'9' || value>(DOWNLOAD_MAX-(unsigned)(*p-'0'))/10) { errno=EINVAL;return -1; }
            value=value*10+(unsigned)(*p-'0');
        }
        if(!value) { errno=EINVAL;return -1; }s->quota=value;
    }
    if(disk_room(directory,0))return -1;
    int n=snprintf(s->temporary,sizeof(s->temporary),"%s/.netsurf-XXXXXX",directory);
    if(n<0 || (size_t)n>=sizeof(s->temporary)) { s->temporary[0]=0;errno=ENAMETOOLONG;return -1; }
    const char *base=suggested?suggested:"download";
    for(const char *p=base;*p;p++)if(*p=='/' || *p=='\\')base=p+1;
    unsigned used=0;
    for(;*base && used+1<sizeof(s->name);base++) {
        unsigned char c=(unsigned char)*base;
        s->name[used++]=(c<32 || c>=127 || strchr(":*?\"<>|",c))?'_':(char)c;
    }
    while(used && (s->name[used-1]==' ' || s->name[used-1]=='.'))used--;
    s->name[used]=0;
    if(!used || !strcmp(s->name,".") || !strcmp(s->name,".."))strcpy(s->name,"download");
    s->fd=mkstemp(s->temporary);
    if(s->fd<0) { s->temporary[0]=0;return -1; }
    if(fcntl(s->fd,F_SETFD,FD_CLOEXEC)<0) { int e=errno;ciuki_download_discard(s);errno=e;return -1; }
    return 0;
}
static int write_all(int fd,const void *data,size_t bytes)
{
    const char *p=data;
    while(bytes) { ssize_t n=write(fd,p,bytes);if(n<0 && errno==EINTR)continue;if(n<=0) { if(!n)errno=EIO;return -1; }p+=n;bytes-=(size_t)n; }
    return 0;
}
int ciuki_download_write(struct ciuki_download_store *s,const void *data,size_t bytes)
{
    if(s->fd<0 || s->complete) { errno=EINVAL;return -1; }
    int error=0;
    if(s->bytes>s->quota || bytes>s->quota-s->bytes)error=EFBIG;
    else if(disk_room(s->temporary,bytes) || write_all(s->fd,data,bytes))error=errno;
    if(error) { ciuki_download_discard(s);errno=error;return -1; }
    s->bytes+=bytes;return 0;
}
int ciuki_download_complete(struct ciuki_download_store *s)
{
    if(s->fd<0 || s->complete) { errno=EINVAL;return -1; }
    if(fsync(s->fd)) { int error=errno;ciuki_download_discard(s);errno=error;return -1; }
    s->complete=1;return 0;
}
int ciuki_download_save(struct ciuki_download_store *s,const char *destination)
{
    if(s->fd<0 || !s->complete || !destination || destination[0]!='/') { errno=EINVAL;return -1; }
    int out=open(destination,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0666);if(out<0)return -1;
    int error=0;
    if(disk_room(destination,s->bytes))error=errno;
    if(!error && lseek(s->fd,0,SEEK_SET)<0)error=errno;
    char buffer[1024];size_t remaining=s->bytes;
    while(!error && remaining) {
        size_t count=remaining<sizeof(buffer)?remaining:sizeof(buffer);
        ssize_t n=read(s->fd,buffer,count);
        if(n<0 && errno==EINTR)continue;
        if(n<=0) { error=n<0?errno:EIO;break; }
        if(write_all(out,buffer,(size_t)n))error=errno;
        remaining-=(size_t)n;
    }
    if(!error && fsync(out))error=errno;
    if(close(out) && !error)error=errno;
    if(error) { unlink(destination);errno=error;return -1; }
    ciuki_download_discard(s);return 0;
}
