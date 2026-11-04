/* SPDX-License-Identifier: MIT
 * Both production Recycle Bin APIs over the same real host filesystem.
 * Controlled clocks suspend a scan at +31 seconds without a wall-clock wait. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "host.h"
#pragma clang diagnostic pop
#include "../../../../apps/files/model.h"

static const struct fm_vfs *base;
static struct fm_vfs native;
static int64_t now_value=1792000000;
static int64_t clock_now(void) { return now_value; }
static uint64_t capacity_of(char drive) { assert(drive=='C');return host_capacity; }
static void mapped(const char *path,char out[1400])
{ int n=snprintf(out,1400,"%s/C%s",host_root,path);assert(n>0 && n<1400); }
static int nstat(void *ctx,const char *path,struct fm_meta *m)
{ (void)ctx;char p[1400];mapped(path,p);return base->stat_path(base->ctx,p,m); }
static int nlist(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{ (void)ctx;char p[1400];mapped(path,p);return base->list(base->ctx,p,flags,emit,arg); }
static int nmkdir(void *ctx,const char *path)
{ (void)ctx;char p[1400];mapped(path,p);return base->mkdir(base->ctx,p); }
static int nunlink(void *ctx,const char *path)
{ (void)ctx;char p[1400];mapped(path,p);return base->unlink(base->ctx,p); }
static int nrmdir(void *ctx,const char *path)
{ (void)ctx;char p[1400];mapped(path,p);return base->rmdir(base->ctx,p); }
static int nopen(void *ctx,const char *path,int create)
{ (void)ctx;char p[1400];mapped(path,p);return base->open(base->ctx,p,create); }
static int nrename(void *ctx,const char *from,const char *to)
{ (void)ctx;char a[1400],b[1400];mapped(from,a);mapped(to,b);return base->rename(base->ctx,a,b); }
static uint32_t get32(const unsigned char *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint64_t get64(const unsigned char *p)
{ return get32(p)|(uint64_t)get32(p+4)<<32; }
static void put32(unsigned char *p,uint32_t n)
{ for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(n>>(8*i)); }
static void put64(unsigned char *p,uint64_t n)
{ put32(p,(uint32_t)n);put32(p+4,(uint32_t)(n>>32)); }
static unsigned read_info(unsigned char *out,unsigned cap)
{
    HANDLE h=CreateFileA("C:\\RECYCLED\\INFO2",0x80000000u,1,0,3,0,0);assert(h!=K32_INVALID);
    DWORD n=GetFileSize(h,0),got=0;assert(n<=cap && ReadFile(h,out,n,&got,0) && got==n && CloseHandle(h));return n;
}
static void win_delete(const char *path)
{
    char multi[261];size_t n=strlen(path);assert(n<260);memcpy(multi,path,n+1);multi[n+1]=0;
    SHELL_FILEOP op={.operation=3,.from=multi,.flags=0x54};assert(!SHFileOperationA(&op) && !op.aborted);
}
static void finish(struct fm_job *job)
{
    for(unsigned i=0;i<200000 && job->state==FM_RUNNING;i++)fm_job_step(job);
    assert(job->state!=FM_RUNNING);
}
static struct fm_job *native_delete(const char *path)
{
    struct rb_policy policy;rb_policy_default(&policy);
    struct fm_job *job=calloc(1,sizeof(*job));assert(job);char *paths[]={(char *)path};
    assert(!rb_delete_job(job,&native,paths,1,&policy,0,0));finish(job);return job;
}
static void destroy(struct fm_job *job) { fm_job_destroy(job);free(job); }
static void clear(void)
{
    const char *dirs[]={"C:\\RECYCLED","C:\\Work"};
    for(unsigned i=0;i<2;i++)if(GetFileAttributesA(dirs[i])!=~0u){
        char multi[261];strcpy(multi,dirs[i]);multi[strlen(dirs[i])+1]=0;
        SHELL_FILEOP op={.operation=3,.from=multi,.flags=0x14};assert(!SHFileOperationA(&op));
    }
}
static void seed(unsigned orphan)
{
    assert(CreateDirectoryA("C:\\RECYCLED",0) && CreateDirectoryA("C:\\Work",0));
    unsigned char info[RB_HEADER+2*RB_RECORD]={0};put32(info,4);put32(info+4,3);put32(info+8,2);put32(info+12,RB_RECORD);
    uint64_t t=(1791999999ull+11644473600ull)*10000000ull;
    for(unsigned i=0;i<2;i++){
        unsigned char *r=info+RB_HEADER+i*RB_RECORD;
        strcpy((char *)r,i?"C:\\Work\\second.bin":"C:\\Work\\first.bin");
        put32(r+260,i+1);put32(r+264,2);put64(r+268,t+(i?1000000:9000000));put32(r+276,40);
        host_sparse(i?"C:\\RECYCLED\\Dc2.bin":"C:\\RECYCLED\\Dc1.bin",40);
    }
    HANDLE h=CreateFileA("C:\\RECYCLED\\INFO2",0x40000000u,0,0,1,0,0);DWORD n=0;
    assert(h!=K32_INVALID && WriteFile(h,info,sizeof(info),&n,0) && n==sizeof(info) && CloseHandle(h));
    host_sparse("C:\\Work\\new.bin",40);
    if(orphan) {
        host_sparse("C:\\RECYCLED\\Dc4.bin",40);
        char p[1400];mapped("/RECYCLED/Dc4.bin",p);
        struct timespec ts[2]={{.tv_sec=1791999999,.tv_nsec=950000000},{.tv_sec=1791999999,.tv_nsec=950000000}};
        assert(!utimensat(AT_FDCWD,p,ts,0));
        host_find_filetime=t+9500000;
    }
}
static void eviction(void)
{
    unsigned char a[RB_HEADER+3*RB_RECORD],b[sizeof(a)];host_capacity=1000;
    for(unsigned orphan=0;orphan<2;orphan++) {
    const char *new_stored=orphan?"C:\\RECYCLED\\Dc5.bin":"C:\\RECYCLED\\Dc3.bin";
    seed(orphan);struct fm_job *job=native_delete("/Work/new.bin");assert(job->state==FM_DONE);destroy(job);
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==~0u);
    assert(GetFileAttributesA(new_stored)==128 && GetFileAttributesA("C:\\Work\\new.bin")==~0u);
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc4.bin")==~0u);
    unsigned n=read_info(a,sizeof(a));assert(n==RB_HEADER+2*RB_RECORD && get32(a+8)==2);
    assert(get32(a+RB_HEADER+260)==1 && get32(a+RB_HEADER+RB_RECORD+260)==(orphan?5u:3u));
    assert(get64(a+RB_HEADER+268)==(1791999999ull+11644473600ull)*10000000ull+9000000);
    clear();seed(orphan);win_delete("C:\\Work\\new.bin");
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==~0u);
    assert(GetFileAttributesA(new_stored)==128 && GetFileAttributesA("C:\\Work\\new.bin")==~0u);
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc4.bin")==~0u);
    assert(read_info(b,sizeof(b))==n && !memcmp(a,b,n));clear();
    }
    host_find_filetime=0;
    puts("PASS fx-os-fileops cross-API eviction: T+900ms index 1 survives, T+100ms index 2 evicted, orphan seconds aligned, identical files and full INFO2 bytes");
}
static unsigned paused;
static void pause_scan(const char *path)
{
    if(strcmp(path,"C:\\RECYCLED\\Dc1\\*"))return;
    host_scan_hook=NULL;paused++;
    struct fm_meta before,after;assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&before));
    /* Advance the native clock beyond the old theft threshold while the
     * Win32 call stack and its lock remain suspended inside this scan. */
    now_value=before.modified+31;
    unsigned char a[2048],b[2048];unsigned n=read_info(a,sizeof(a));
    struct fm_job *job=native_delete("/Work/native.txt");
    assert(job->state==FM_FAILED && job->error==EBUSY && !job->completed);destroy(job);
    assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&after) && before.ino==after.ino && before.modified==after.modified);
    assert(read_info(b,sizeof(b))==n && !memcmp(a,b,n));
    assert(GetFileAttributesA("C:\\Work\\native.txt")==128);
}
static void scan_lock(void)
{
    host_capacity=1000000;
    assert(shell_mkdirs("C:\\Work\\old-dir"));host_put("C:\\Work\\old-dir\\leaf.txt","old contents");
    win_delete("C:\\Work\\old-dir");host_put("C:\\Work\\win.txt","Win32 contents");host_put("C:\\Work\\native.txt","native contents");
    host_scan_hook=pause_scan;win_delete("C:\\Work\\win.txt");assert(paused==1 && !host_scan_hook);
    assert(GetFileAttributesA("C:\\RECYCLED\\INFO2.lck")==~0u);
    struct fm_job *job=native_delete("/Work/native.txt");assert(job->state==FM_DONE);destroy(job);
    unsigned char info[RB_HEADER+3*RB_RECORD];assert(read_info(info,sizeof(info))==sizeof(info) && get32(info+8)==3);
    assert(!strcmp((char *)info+RB_HEADER,"C:\\Work\\old-dir"));
    assert(!strcmp((char *)info+RB_HEADER+RB_RECORD,"C:\\Work\\win.txt"));
    assert(!strcmp((char *)info+RB_HEADER+2*RB_RECORD,"C:\\Work\\native.txt"));
    /* Prove both original-path records are usable, not just present. */
    job=calloc(1,sizeof(*job));assert(job);char *paths[]={"/RECYCLED/Dc2.txt","/RECYCLED/Dc3.txt"};
    assert(!rb_restore_job(job,&native,paths,2));finish(job);assert(job->state==FM_DONE);destroy(job);
    const char *names[]={"C:\\Work\\win.txt","C:\\Work\\native.txt"};
    const char *expected[]={"Win32 contents","native contents"};
    for(unsigned i=0;i<2;i++){
        HANDLE h=CreateFileA(names[i],0x80000000u,1,0,3,0,0);char data[32]={0};DWORD n=0;
        assert(h!=K32_INVALID && ReadFile(h,data,sizeof(data)-1,&n,0) && CloseHandle(h));assert(!strcmp(data,expected[i]));
    }
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc2.txt")==~0u && GetFileAttributesA("C:\\RECYCLED\\Dc3.txt")==~0u);
    assert(read_info(info,sizeof(info))==RB_HEADER+RB_RECORD && get32(info+8)==1);clear();
    puts("PASS fx-os-fileops cross-API lock: Win32 scan paused at +31s, native contention preserves owner/journal/source, retry preserves both restore records and restores bytes");
}
int main(int argc,char **argv)
{
    assert(argc==2);host_init(argv[1]);base=fm_native_vfs();native=*base;
    native.stat_path=nstat;native.list=nlist;native.mkdir=nmkdir;native.rename=nrename;native.unlink=nunlink;
    native.rmdir=nrmdir;native.open=nopen;rb_clock_hook=clock_now;rb_capacity_hook=capacity_of;
    assert(shell_mkdirs("C:\\system\\settings"));eviction();scan_lock();host_finish();return 0;
}
