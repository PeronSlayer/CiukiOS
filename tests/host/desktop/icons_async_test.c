/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "deskui.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static pthread_t ui;
static int guarded,blocked,entered,released,fail_thread;
static unsigned reads,wakes;
static uint64_t now(void)
{ struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC,&t)); return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static void wake(void *ctx) { (void)ctx; __atomic_add_fetch(&wakes,1,__ATOMIC_RELEASE); }
ssize_t __real_pread(int,void *,size_t,off_t);
ssize_t __wrap_pread(int fd,void *data,size_t bytes,off_t offset)
{
    if (guarded) assert(!pthread_equal(pthread_self(),ui));
    pthread_mutex_lock(&lock); ++reads;
    if (blocked) {
        entered=1; pthread_cond_signal(&changed);
        while (!released) pthread_cond_wait(&changed,&lock);
    }
    pthread_mutex_unlock(&lock);
    return __real_pread(fd,data,bytes,offset);
}
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *t,const pthread_attr_t *a,void *(*f)(void *),void *p)
{ return fail_thread ? EAGAIN : __real_pthread_create(t,a,f,p); }
int main(int argc,char **argv)
{
    assert(argc==4); ui=pthread_self();
    assert(!du_icon_paths(argv[1],argv[2]));
    const struct du_icon *folder=du_icon("folder",32),*ciuki=du_icon("ciuki",32);
    assert(folder && ciuki);
    fail_thread=!strcmp(argv[3],"fail");
    assert(du_icons_async_start(wake,NULL)==(fail_thread ? -EAGAIN : 0));
    guarded=1;
    if (fail_thread) {
        unsigned before=reads;
        assert(du_icon("folder",32)==folder && du_icon("ciuki",32)==ciuki);
        assert(!du_icon("drive-optical",48) && reads==before);
        du_icons_async_stop(); puts("PASS fx-deskstall icons: thread failure keeps cached identity and never falls back to UI I/O"); return 0;
    }
    blocked=1;
    assert(!du_icon("drive-optical",48));
    pthread_mutex_lock(&lock); while (!entered) pthread_cond_wait(&changed,&lock); pthread_mutex_unlock(&lock);
    uint64_t begin=now(),max=0; unsigned turns=0;
    do {
        uint64_t at=now();
        assert(du_icon("folder",32)==folder && du_icon("ciuki",32)==ciuki);
        assert(!du_icon("drive-optical",48));
        uint64_t elapsed=now()-at; if (elapsed>max) max=elapsed;
        ++turns; struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    } while (now()-begin<2100000000ull);
    assert(max<20000000ull && turns>100);
    pthread_mutex_lock(&lock); released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    const struct du_icon *icon=NULL;
    for (unsigned i=0;i<5000 && !icon;i++) { icon=du_icon("drive-optical",48); struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    assert(icon && du_icons_async_generation() && __atomic_load_n(&wakes,__ATOMIC_ACQUIRE));
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<48*48;i++) for (unsigned b=0;b<4;b++) hash=(hash^((icon->argb[i]>>(b*8))&255u))*16777619u;
    du_icons_async_stop(); unsigned before=reads;
    assert(du_icon("drive-optical",48)==icon && !du_icon("not-an-icon",16) && before==reads);
    printf("PASS fx-deskstall icons: blocked_ms=2100 turns=%u lookup_max_us=%llu bound_us=20000 hash=%08x\n",turns,(unsigned long long)(max/1000),hash);
}
