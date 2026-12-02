/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "wallpaper_io.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int block_write,writing,released,failure;
static unsigned sync_calls,frame_writes,geometry_decodes;
static void geometry_stage(const char *name) { if (!strcmp(name,"wallpaper_decoded")) geometry_decodes++; }
static size_t largest;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n)
{
    size_t old=__atomic_load_n(&largest,__ATOMIC_RELAXED);
    while (old<n && !__atomic_compare_exchange_n(&largest,&old,n,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
    return __real_malloc(n);
}
ssize_t __real_write(int,const void *,size_t);
ssize_t __wrap_write(int fd,const void *p,size_t n)
{
    if (fd!=STDERR_FILENO) {
        pthread_mutex_lock(&gate);
        if (block_write) { writing=1; pthread_cond_broadcast(&changed); while (!released) pthread_cond_wait(&changed,&gate); }
        pthread_mutex_unlock(&gate);
        if (failure==1) { errno=ENOSPC; return -1; }
        if (failure==5) { if (frame_writes++) { errno=EIO; return -1; } if (n>4096) n=4096; }
    }
    return __real_write(fd,p,n);
}
int __real_fsync(int);
int __wrap_fsync(int fd) { if (failure==2 || (failure==4 && ++sync_calls==2)) { errno=EIO; return -1; } return __real_fsync(fd); }
int __real_rename(const char *,const char *);
int __wrap_rename(const char *a,const char *b) { if (failure==3) { errno=EACCES; return -1; } return __real_rename(a,b); }
static uint64_t ns(void) { struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC,&t)); return (uint64_t)t.tv_sec*1000000000+t.tv_nsec; }
static void key(char out[DESK_WALL_NAME_MAX],const struct desk_wall_request *r)
{ struct stat s; assert(!stat(r->path,&s)); desk_wall_cache_name(out,r,s.st_size,s.st_mtime); }
static uint32_t *take(struct desk_wall_worker *w,unsigned serial,int want_hit)
{
    uint32_t *pixels=NULL; int error=0,hit=0; uint64_t begin=ns();
    while (!desk_wall_worker_take(w,serial,&pixels,&error,&hit)) {
        assert(ns()-begin<5000000000ull); struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(!error && pixels && hit==want_hit); return pixels;
}
static void decode(const char *path)
{
    FILE *f=fopen(path,"rb"); assert(f); assert(!fseek(f,0,SEEK_END)); long size=ftell(f); rewind(f);
    uint8_t *data=malloc((size_t)size); assert(data && fread(data,1,size,f)==(size_t)size); fclose(f);
    __atomic_store_n(&largest,0,__ATOMIC_RELAXED);
    uint64_t start=ns(); struct desk_image image={0};
    assert(!desk_image_decode_wallpaper(data,size,1024,712,CFG_WALL_FILL,&image));
    uint64_t elapsed=ns()-start;
    assert(image.width==2000 && image.height==1500); /* 1/2 IDCT / streamed PNG */
    assert(elapsed<2000000000ull); /* ASan host budget, not a T23 claim */
    size_t max=__atomic_load_n(&largest,__ATOMIC_RELAXED);
    assert(max<=24u*1024u*1024u); /* no 48 MB RGB source allocation */
    printf("DECODE %s output=%ux%u ms=%llu largest_malloc=%zu budget_ms=2000\n",strrchr(path,'/')+1,image.width,image.height,(unsigned long long)(elapsed/1000000),max);
    desk_image_free(&image);
    assert(desk_image_decode_wallpaper(data,(size_t)size/2,1024,712,CFG_WALL_FILL,&image)); assert(!image.pixels);
    /* Original pixel geometry is retained for unscaled placement. */
    assert(!desk_image_decode_wallpaper(data,size,1024,712,CFG_WALL_CENTER,&image));
    assert(image.width==4000 && image.height==3000); desk_image_free(&image);
    assert(!desk_image_decode_wallpaper(data,size,1024,712,CFG_WALL_TILE,&image));
    assert(image.width==4000 && image.height==3000); desk_image_free(&image); free(data);
}
static void png_reference(const char *path)
{
    FILE *f=fopen(path,"rb"); assert(f); assert(!fseek(f,0,SEEK_END)); long size=ftell(f); rewind(f);
    uint8_t *data=malloc(size); assert(data && fread(data,1,size,f)==(size_t)size); fclose(f);
    struct desk_image full={0},small={0};
    assert(!desk_image_decode(data,size,&full));
    assert(!desk_image_decode_wallpaper(data,size,32,20,CFG_WALL_FILL,&small));
    unsigned denom=1;
    while (denom<8 && (full.width+2*denom-1)/(2*denom)>=32 && (full.height+2*denom-1)/(2*denom)>=20) denom*=2;
    assert(denom>1 && small.width==(full.width+denom-1)/denom && small.height==(full.height+denom-1)/denom);
    for (unsigned y=0;y<small.height;y++) for (unsigned x=0;x<small.width;x++) {
        unsigned sums[4]={0},count=0;
        for (unsigned dy=0;dy<denom && y*denom+dy<full.height;dy++)
            for (unsigned dx=0;dx<denom && x*denom+dx<full.width;dx++) {
                uint32_t v=full.pixels[(size_t)(y*denom+dy)*full.width+x*denom+dx];
                unsigned alpha=v>>24; count++; sums[0]+=alpha;
                sums[1]+=((v>>16)&255)*alpha; sums[2]+=((v>>8)&255)*alpha; sums[3]+=(v&255)*alpha;
            }
        uint32_t value=((sums[0]+count/2)/count)<<24;
        if (sums[0]) value|=((sums[1]+sums[0]/2)/sums[0])<<16|((sums[2]+sums[0]/2)/sums[0])<<8|(sums[3]+sums[0]/2)/sums[0];
        assert(value==small.pixels[(size_t)y*small.width+x]);
    }
    desk_image_free(&small); desk_image_free(&full); free(data);
    puts("PASS streaming PNG matches independent full decode + premultiplied area average");
}
int main(int argc,char **argv)
{
    assert(argc>=3);
    if (!strcmp(argv[1],"geometry")) {
        struct desk_wall_request r={.width=1024,.height=768,.top=250,.bottom=250,.mode=CFG_WALL_FILL};
        assert(strlen(argv[2])<sizeof(r.path)); strcpy(r.path,argv[2]);
        struct desk_wall_worker w; assert(!desk_wall_worker_start(&w,NULL,geometry_stage));
        unsigned serial=desk_wall_worker_submit(&w,&r); free(take(&w,serial,0)); assert(geometry_decodes==1);
        r.top=24; r.bottom=32;
        serial=desk_wall_worker_submit(&w,&r); uint32_t *actual=take(&w,serial,0); assert(geometry_decodes==2);
        uint32_t *expected; int hit; assert(!desk_wall_prepare(&r,NULL,&expected,&hit,NULL));
        assert(!memcmp(actual,expected,1024u*768u*4)); free(actual); free(expected);
        desk_wall_worker_stop(&w);
        puts("PASS reduced source invalidated when work-area growth needs a larger decode"); return 0;
    }
    if (!strcmp(argv[1],"profile")) {
        char cache[512],expected[512];
        assert(!unsetenv("CIUKI_PROFILE_SETTINGS") && !unsetenv("CIUKI_SETTINGS"));
        assert(!desk_wall_runtime_cache(cache));
        assert(!setenv("CIUKI_PROFILE_SETTINGS","/System/settings/desktop.cfg",1));
        assert(!desk_wall_runtime_cache(cache));
        assert(!setenv("CIUKI_PROFILE_SETTINGS",argv[2],1));
        snprintf(expected,sizeof(expected),"%.*s/wallpaper-cache",(int)(strrchr(argv[2],'/')-argv[2]),argv[2]);
        assert(desk_wall_runtime_cache(cache) && !strcmp(cache,expected));
        puts("PASS persistent profile cache location; profile-less and machine-settings profiles never write machine frames"); return 0;
    }
    if (!strcmp(argv[1],"png-reference")) { png_reference(argv[2]); return 0; }
    if (!strcmp(argv[1],"decode")) { decode(argv[2]); return 0; }
    assert(argc==4 || argc==5);
    struct desk_wall_request r={.width=1024,.height=768,.top=24,.bottom=32,.colour=0x2b4a63,.mode=CFG_WALL_FILL};
    assert(strlen(argv[2])<sizeof(r.path)); strcpy(r.path,argv[2]);
    char name[DESK_WALL_NAME_MAX]; key(name,&r); printf("KEY %s\n",name);
    uint32_t *pixels=NULL;
    if (!strcmp(argv[1],"boot2")) {
        uint64_t start=ns(); assert(!desk_wall_preload(&r,argv[3],&pixels,NULL));
        printf("BOOT2 preload_ms=%llu bytes=3145728\n",(unsigned long long)((ns()-start)/1000000));
        uint32_t *expected=NULL; int hit; assert(!desk_wall_prepare(&r,NULL,&expected,&hit,NULL));
        assert(!memcmp(pixels,expected,1024u*768u*4)); free(expected); free(pixels); return 0;
    }
    if (argc==5) failure=atoi(argv[4]);
    block_write=1;
    struct desk_wall_worker w; assert(!desk_wall_worker_start(&w,argv[3],NULL));
    uint64_t start=ns(); unsigned serial=desk_wall_worker_submit(&w,&r);
    pixels=take(&w,serial,0); free(pixels);
    /* Persistence can be indefinitely stalled and the completed wallpaper
     * is already collectible. A new UI request can still enter the mailbox. */
    pthread_mutex_lock(&gate); while (!writing) pthread_cond_wait(&changed,&gate);
    assert(!pthread_mutex_trylock(&w.lock)); pthread_mutex_unlock(&w.lock);
    assert(ns()-start<2000000000ull);
    serial=desk_wall_worker_submit(&w,&r);
    released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    pixels=take(&w,serial,1); free(pixels);
    desk_wall_worker_stop(&w);
    char file[1024]; snprintf(file,sizeof(file),"%s/%s",argv[3],name);
    struct stat s;
    if (failure && failure!=4) assert(stat(file,&s) && errno==ENOENT);
    else assert(!stat(file,&s) && s.st_size==3145728);
    snprintf(file,sizeof(file),"%s/%s.new",argv[3],name);
    assert(stat(file,&s) && errno==ENOENT);
    puts("PASS publication before persistence, responsive mailbox, synced frame, write/sync/rename failures optional");
    return 0;
}
