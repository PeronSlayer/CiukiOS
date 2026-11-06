/* SPDX-License-Identifier: MIT */
#include "download_store.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <pthread.h>
#if defined(__ciuki__) && !defined(CIUKI_HOST)
#include <ciuki/media.h>
#else
#include <sys/statvfs.h>
#endif
#define DOWNLOAD_MAX (256u*1024u*1024u)
#define DISK_RESERVE (1024u*1024u)
struct ciuki_download_task {
    pthread_mutex_t lock;
    pthread_t thread;
    struct ciuki_download_store store;
    char destination[560];
    size_t progress;
    int (*confirm)(const char *);
    int cancelled,committed,done,abandoned,error;
};
static int task_progress(struct ciuki_download_task *t,size_t bytes)
{
    if(!t)return 0;
    pthread_mutex_lock(&t->lock);
    t->progress=bytes;int cancelled=t->cancelled;
    pthread_mutex_unlock(&t->lock);
    if(cancelled) { errno=ECANCELED;return -1; }return 0;
}
/* Query the actual destination filesystem. Never use a counting upper bound. */
static int disk_room(const char *path,size_t bytes)
{
    uint64_t free_bytes;
#if defined(__ciuki__) && !defined(CIUKI_HOST)
    unsigned drive=2;
    if(!strncmp(path,"/mnt/",5)) {
        unsigned letter=(unsigned char)path[5];if(letter>='a' && letter<='z')letter-=32;
        if(letter>='A' && letter<='Z' && (!path[6] || path[6]=='/'))drive=letter-'A';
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
    free(s->buffer);s->buffer=NULL;s->buffered=0;
    if(s->fd>=0)close(s->fd);
    if(s->temporary[0])unlink(s->temporary);
    s->fd=-1;s->temporary[0]=0;s->complete=0;
}
int ciuki_download_begin(struct ciuki_download_store *s,const char *directory,const char *suggested)
{
    *s=(struct ciuki_download_store){.fd=-1,.confirm_open=1};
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
    s->buffer=malloc(CIUKI_DOWNLOAD_BUFFER);
    if(!s->buffer) { int e=ENOMEM;ciuki_download_discard(s);errno=e;return -1; }
    return 0;
}
static int write_all(int fd,const void *data,size_t bytes,struct ciuki_download_task *t,size_t offset)
{
    const char *p=data;
    while(bytes) {
        if(task_progress(t,offset))return -1;
        ssize_t n=write(fd,p,bytes);if(n<0 && errno==EINTR)continue;
        if(n<=0) { if(!n)errno=EIO;return -1; }p+=n;bytes-=(size_t)n;offset+=(size_t)n;
    }
    return 0;
}
int ciuki_download_write(struct ciuki_download_store *s,const void *data,size_t bytes)
{
    if(s->fd<0 || s->complete) { errno=EINVAL;return -1; }
    int error=0;
    if(s->bytes>s->quota || bytes>s->quota-s->bytes)error=EFBIG;
    const unsigned char *p=data;
    size_t remaining=bytes;
    while(!error && remaining) {
        size_t n=CIUKI_DOWNLOAD_BUFFER-s->buffered;
        if(n>remaining)n=remaining;
        memcpy(s->buffer+s->buffered,p,n);s->buffered+=n;p+=n;remaining-=n;
        if(s->buffered==CIUKI_DOWNLOAD_BUFFER) {
            /* Free-space queries and writes follow disk batches, not TCP
             * packets or HTTP callbacks. Include all bytes still in RAM. */
            if(disk_room(s->temporary,s->buffered) ||
               write_all(s->fd,s->buffer,s->buffered,NULL,0))error=errno;
            else s->buffered=0;
        }
    }
    if(error) { ciuki_download_discard(s);errno=error;return -1; }
    s->bytes+=bytes;return 0;
}
int ciuki_download_complete(struct ciuki_download_store *s)
{
    if(s->fd<0 || s->complete) { errno=EINVAL;return -1; }
    if((s->buffered && (disk_room(s->temporary,s->buffered) ||
        write_all(s->fd,s->buffer,s->buffered,NULL,0))) || fsync(s->fd)) {
        int error=errno;ciuki_download_discard(s);errno=error;return -1;
    }
    s->buffered=0;
    s->complete=1;return 0;
}
static int save_store(struct ciuki_download_store *s,const char *destination,struct ciuki_download_task *t)
{
    if(s->fd<0 || !s->complete || !destination || destination[0]!='/') { errno=EINVAL;return -1; }
    int out=open(destination,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0666);if(out<0)return -1;
    int error=0;
    if(disk_room(destination,s->bytes))error=errno;
    if(!error && lseek(s->fd,0,SEEK_SET)<0)error=errno;
    unsigned char *buffer=s->buffer;size_t remaining=s->bytes;
    while(!error && remaining) {
        if(task_progress(t,s->bytes-remaining)) { error=errno;break; }
        size_t count=remaining<CIUKI_DOWNLOAD_BUFFER?remaining:CIUKI_DOWNLOAD_BUFFER,got=0;
        /* A short source read must not turn into a small destination write. */
        while(got<count && !error) {
            if(task_progress(t,s->bytes-remaining)) { error=errno;break; }
            ssize_t n=read(s->fd,buffer+got,count-got);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)error=n<0?errno:EIO;
            else got+=(size_t)n;
        }
        if(!error && write_all(out,buffer,count,t,s->bytes-remaining))error=errno;
        remaining-=got;
    }
    if(!error && task_progress(t,s->bytes))error=errno;
    if(!error && fsync(out))error=errno;
    if(!error && task_progress(t,s->bytes))error=errno;
    if(close(out) && !error)error=errno;
    if(error) { unlink(destination);errno=error;return -1; }
    return 0;
}
int ciuki_download_save(struct ciuki_download_store *s,const char *destination)
{
    if(save_store(s,destination,NULL))return -1;
    ciuki_download_discard(s);return 0;
}
static void task_free(struct ciuki_download_task *t)
{ pthread_mutex_destroy(&t->lock);free(t); }
static void *download_worker(void *arg)
{
    struct ciuki_download_task *t=arg;
    int saving=t->destination[0]!=0,error=0;
    if(task_progress(t,0))error=errno;
    else if(saving ? save_store(&t->store,t->destination,t) : ciuki_download_complete(&t->store))error=errno;
    pthread_mutex_lock(&t->lock);
    int cancelled=t->cancelled;t->committed=1;
    pthread_mutex_unlock(&t->lock);
    /* Cancellation wins up to commit, including during a blocking fsync. */
    if(cancelled) {
        if(saving && !error)unlink(t->destination);
        error=ECANCELED;
    }
    if(cancelled || (saving && !error))ciuki_download_discard(&t->store);
    if(!cancelled && saving && !error && t->confirm)t->store.confirm_open=t->confirm(t->destination)!=0;
    pthread_mutex_lock(&t->lock);
    t->error=error;t->done=1;int abandoned=t->abandoned;
    pthread_mutex_unlock(&t->lock);
    if(abandoned) { ciuki_download_discard(&t->store);task_free(t); }
    return NULL;
}
struct ciuki_download_task *ciuki_download_task_start(struct ciuki_download_store *s,const char *destination)
{ return ciuki_download_task_start_checked(s,destination,NULL); }
struct ciuki_download_task *ciuki_download_task_start_checked(struct ciuki_download_store *s,const char *destination,int (*confirm)(const char *))
{
    if(s->fd<0 || (destination && (!s->complete || destination[0]!='/'))) { errno=EINVAL;return NULL; }
    if(destination && strlen(destination)>=sizeof(((struct ciuki_download_task *)0)->destination)) { errno=ENAMETOOLONG;return NULL; }
    struct ciuki_download_task *t=calloc(1,sizeof(*t));if(!t)return NULL;
    t->store=*s;t->store.confirm_open=1;t->confirm=confirm;if(destination)strcpy(t->destination,destination);
    int error=pthread_mutex_init(&t->lock,NULL);
    if(error) { free(t);errno=error;return NULL; }
    pthread_attr_t attr;error=pthread_attr_init(&attr);
    if(!error) {
        error=pthread_attr_setstacksize(&attr,128*1024);
        if(!error)error=pthread_create(&t->thread,&attr,download_worker,t);
        pthread_attr_destroy(&attr);
    }
    if(error) { task_free(t);errno=error;return NULL; }
    s->fd=-1;s->temporary[0]=0;s->complete=0;s->buffer=NULL;s->buffered=0;
    return t;
}
int ciuki_download_task_take(struct ciuki_download_task *t,struct ciuki_download_store *s,size_t *progress,int *error)
{
    pthread_mutex_lock(&t->lock);
    *progress=t->progress;int done=t->done;
    pthread_mutex_unlock(&t->lock);
    if(!done)return 0;
    pthread_join(t->thread,NULL);*s=t->store;*error=t->error;task_free(t);return 1;
}
void ciuki_download_task_cancel(struct ciuki_download_task *t)
{
    pthread_mutex_lock(&t->lock);if(!t->committed)t->cancelled=1;pthread_mutex_unlock(&t->lock);
}
void ciuki_download_task_abandon(struct ciuki_download_task *t)
{
    pthread_mutex_lock(&t->lock);
    if(!t->committed)t->cancelled=1;
    int done=t->done;
    if(!done) { t->abandoned=1;pthread_detach(t->thread); }
    pthread_mutex_unlock(&t->lock);
    if(done) { pthread_join(t->thread,NULL);ciuki_download_discard(&t->store);task_free(t); }
}
