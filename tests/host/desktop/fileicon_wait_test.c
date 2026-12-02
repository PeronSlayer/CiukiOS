/* SPDX-License-Identifier: MIT -- completion of work owned by another Files window. */
#include "deskui.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int closed=1,entered;
static atomic_int cancel_wait,finished,started;
static int answer;
static int registry(const char *key,const char *value,char *out,unsigned cap)
{
    (void)value;
    if (strcmp(key,".u13gate\\DefaultIcon")) return -1;
    pthread_mutex_lock(&lock); entered=1; pthread_cond_broadcast(&changed);
    while (closed) pthread_cond_wait(&changed,&lock);
    pthread_mutex_unlock(&lock);
    snprintf(out,cap,"C:\\drive.ico"); return 0;
}
static int cancelled(void *ctx) { (void)ctx; return atomic_load(&cancel_wait); }
static void *join_icon(void *ctx)
{
    (void)ctx; atomic_store(&started,1);
    answer=du_file_icon_warm_wait("/subject.u13gate",7,5,cancelled,NULL);
    atomic_store(&finished,1); return NULL;
}
int main(int argc,char **argv)
{
    assert(argc==2 && !du_file_icons_root(argv[1])); du_file_icon_registry=registry;
    assert(du_file_icons_cache_load("/cache")<0);
    assert(!du_file_icons_start(NULL,NULL));
    assert(!du_file_icon_flags("/subject.u13gate",7,16,0));
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=5;
    pthread_mutex_lock(&lock);
    while (!entered) assert(!pthread_cond_timedwait(&changed,&lock,&until));
    pthread_mutex_unlock(&lock);
    /* The old warm API answers pending, not ready. The completion barrier
     * must stay pending, then stop promptly on cancelled navigation. */
    assert(!du_file_icon_warm("/subject.u13gate",7,5));
    assert(!du_file_icon_cached("/subject.u13gate",7,16));
    pthread_t waiter; assert(!pthread_create(&waiter,NULL,join_icon,NULL));
    while (!atomic_load(&started)) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
    struct timespec t={0,40000000}; nanosleep(&t,NULL); assert(!atomic_load(&finished));
    atomic_store(&cancel_wait,1); assert(!pthread_join(waiter,NULL)); assert(answer==-ECANCELED);
    atomic_store(&cancel_wait,0); atomic_store(&finished,0); atomic_store(&started,0);
    assert(!pthread_create(&waiter,NULL,join_icon,NULL));
    while (!atomic_load(&started)) { struct timespec t2={0,1000000}; nanosleep(&t2,NULL); }
    nanosleep(&t,NULL); assert(!atomic_load(&finished));
    pthread_mutex_lock(&lock); closed=0; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    assert(!pthread_join(waiter,NULL) && answer==1);
    const uint32_t *a=du_file_icon_cached("/subject.u13gate",7,16),*b=du_file_icon_cached("/subject.u13gate",7,32);
    assert(a && b && a[0]==0xff1795c1 && b[0]==0xff1795c1);
    assert(!du_file_icon_cached("/subject.u13gate",8,16));
    assert(!du_file_icons_cache_save()); du_file_icons_stop();
    char path[4096]; snprintf(path,sizeof(path),"%s/drive.ico",argv[1]);
    FILE *file=fopen(path,"r+b"); assert(file);
    unsigned char buffer[8192]; size_t bytes=fread(buffer,1,sizeof(buffer),file),replaced=0;
    for (size_t i=0;i+4<=bytes;i++) if (!memcmp(buffer+i,"\xc1\x95\x17\xff",4)) {
        memcpy(buffer+i,"\x17\x5d\xc1\xff",4); replaced++; i+=3;
    }
    assert(replaced==16*16+32*32 && !fseek(file,0,SEEK_SET));
    assert(fwrite(buffer,1,bytes,file)==bytes && !fclose(file));
    assert(du_file_icons_cache_load("/cache")>0);
    assert(du_file_icon_warm_wait("/subject.u13gate",8,5,NULL,NULL)==1);
    a=du_file_icon_cached("/subject.u13gate",8,16); b=du_file_icon_cached("/subject.u13gate",8,32);
    assert(a && b && a[0]==0xffc15d17 && b[0]==0xffc15d17);
    du_file_icons_stop();
    puts("PASS fx-u13stfiles icon completion: running extraction gate, cancellation, both pixel sizes, stale generation refused and changed persistent generation re-extracted");
}
