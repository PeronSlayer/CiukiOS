/* Worker ownership, stalled I/O, progress/cancel and retry. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/download_store.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t gate_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_wake=PTHREAD_COND_INITIALIZER;
static int gate_kind,skip,entered,released,create_error,sync_error;
static pthread_t ui_thread;
static void stall(int kind)
{
    pthread_mutex_lock(&gate_lock);
    if(gate_kind==kind) {
        assert(!pthread_equal(pthread_self(),ui_thread));
        if(skip)skip--;
        else {
            gate_kind=0;entered=1;pthread_cond_broadcast(&gate_wake);
            while(!released)pthread_cond_wait(&gate_wake,&gate_lock);
        }
    }
    pthread_mutex_unlock(&gate_lock);
}
ssize_t __real_read(int,void *,size_t);
ssize_t __wrap_read(int fd,void *p,size_t n) { stall(1);return __real_read(fd,p,n); }
int __real_fsync(int);
int __wrap_fsync(int fd) { stall(2);if(sync_error) { sync_error=0;errno=ENOSPC;return -1; }return __real_fsync(fd); }
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *t,const pthread_attr_t *a,void *(*f)(void *),void *p)
{ return create_error?EAGAIN:__real_pthread_create(t,a,f,p); }
static void arm(int kind,int skip_calls)
{
    pthread_mutex_lock(&gate_lock);gate_kind=kind;skip=skip_calls;entered=released=0;pthread_mutex_unlock(&gate_lock);
}
static void wait_gate(void)
{
    struct timespec end;assert(!clock_gettime(CLOCK_REALTIME,&end));end.tv_sec+=5;
    pthread_mutex_lock(&gate_lock);
    while(!entered)assert(!pthread_cond_timedwait(&gate_wake,&gate_lock,&end));
    pthread_mutex_unlock(&gate_lock);
}
static void release_gate(void)
{
    pthread_mutex_lock(&gate_lock);released=1;pthread_cond_broadcast(&gate_wake);pthread_mutex_unlock(&gate_lock);
}
static int take(struct ciuki_download_task *t,struct ciuki_download_store *s)
{
    size_t progress=0;int error=-1;
    for(unsigned tries=0;tries<5000;tries++) {
        if(ciuki_download_task_take(t,s,&progress,&error))return error;
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(!"worker timed out");return -1;
}
static void begin(struct ciuki_download_store *s,const char *directory)
{
    char data[4096];memset(data,'C',sizeof(data));
    assert(!ciuki_download_begin(s,directory,"Ciuki.txt"));
    assert(!ciuki_download_write(s,data,sizeof(data)));
}
static int temporaries(const char *directory)
{
    DIR *dir=opendir(directory);assert(dir);struct dirent *e;int count=0;
    while((e=readdir(dir)))if(!strncmp(e->d_name,".netsurf-",9))count++;
    assert(!closedir(dir));return count;
}
static int confirm_on_worker(const char *path)
{
    assert(!pthread_equal(pthread_self(),ui_thread));
    assert(!access(path,F_OK));return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2);ui_thread=pthread_self();
    struct ciuki_download_store s;char destination[700],temporary[560];
    snprintf(destination,sizeof(destination),"%s/worker.bin",argv[1]);
    begin(&s,argv[1]);
    char extra[4096];memset(extra,'C',sizeof(extra));
    for(unsigned i=1;i<32;i++)assert(!ciuki_download_write(&s,extra,sizeof(extra)));
    int fd=s.fd;strcpy(temporary,s.temporary);
    create_error=1;assert(!ciuki_download_task_start(&s,NULL) && errno==EAGAIN);
    assert(s.fd==fd && !strcmp(s.temporary,temporary));create_error=0;
    struct ciuki_download_task *t=ciuki_download_task_start(&s,NULL);assert(t && s.fd==-1 && !s.temporary[0]);
    assert(!take(t,&s) && s.complete);
    /* Cancel a save after progress, with read held indefinitely by the test. */
    arm(1,1);t=ciuki_download_task_start(&s,destination);assert(t);wait_gate();
    size_t progress;int error;
    for(unsigned i=0;i<100;i++)assert(!ciuki_download_task_take(t,&s,&progress,&error) && progress==65536);
    ciuki_download_task_cancel(t);release_gate();assert(take(t,&s)==ECANCELED);
    assert(access(destination,F_OK) && access(temporary,F_OK) && !temporaries(argv[1]));
    /* The UI also stays free while destination fsync is stalled. */
    begin(&s,argv[1]);assert(!ciuki_download_complete(&s));arm(2,0);
    t=ciuki_download_task_start(&s,destination);assert(t);wait_gate();
    assert(!ciuki_download_task_take(t,&s,&progress,&error) && progress==4096);
    ciuki_download_task_cancel(t);release_gate();assert(take(t,&s)==ECANCELED);
    assert(access(destination,F_OK) && !temporaries(argv[1]));
    /* Staging flush is off the UI too, including zero-length files. */
    assert(!ciuki_download_begin(&s,argv[1],"empty"));arm(2,0);
    t=ciuki_download_task_start(&s,NULL);assert(t);wait_gate();
    assert(!ciuki_download_task_take(t,&s,&progress,&error));ciuki_download_task_cancel(t);
    release_gate();assert(take(t,&s)==ECANCELED && !temporaries(argv[1]));
    /* Duplicate failure returns staging ownership for a subsequent retry. */
    begin(&s,argv[1]);assert(!ciuki_download_complete(&s));
    FILE *out=fopen(destination,"wb");assert(out && !fclose(out));
    t=ciuki_download_task_start(&s,destination);assert(t && take(t,&s)==EEXIST && s.complete);
    assert(!unlink(destination));sync_error=1;
    t=ciuki_download_task_start(&s,destination);assert(t && take(t,&s)==ENOSPC && s.complete);
    assert(access(destination,F_OK) && !access(s.temporary,F_OK));
    t=ciuki_download_task_start(&s,destination);assert(t && !take(t,&s));
    char data[4097]={0};out=fopen(destination,"rb");assert(out && fread(data,1,sizeof(data),out)==4096 && !fclose(out));
    for(unsigned i=0;i<4096;i++)assert(data[i]=='C');assert(!unlink(destination));
    /* Abandon transfers lifetime/cleanup while I/O is still stalled. */
    begin(&s,argv[1]);assert(!ciuki_download_complete(&s));arm(1,0);
    t=ciuki_download_task_start(&s,destination);assert(t);wait_gate();
    ciuki_download_task_abandon(t);release_gate();
    for(unsigned i=0;temporaries(argv[1]) && i<5000;i++) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(!temporaries(argv[1]) && access(destination,F_OK));
    begin(&s,argv[1]);assert(!ciuki_download_complete(&s));
    t=ciuki_download_task_start_checked(&s,destination,confirm_on_worker);assert(t);
    assert(!take(t,&s) && !s.confirm_open && !unlink(destination));
    puts("PASS worker: bounded ownership, create failure, copy/flush progress, cancellation during read/fsync, empty flush, duplicate retry/hash readback, nonblocking abandonment/cleanup");
    return 0;
}
