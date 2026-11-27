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
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "host.h"
#pragma clang diagnostic pop
#include "../../../../apps/files/model.h"
#include "../../../../apps/files/operations.h"
#include <w32/server.h>

static const struct fm_vfs *base;
static struct fm_vfs native;
static int64_t now_value=1792000000;
static int64_t clock_now(void) { return now_value; }
static uint64_t capacity_of(char drive) { assert(drive=='C');return host_capacity; }
static int transaction_guard(unsigned acquire)
{
    struct {struct w32r_request h;char empty[2];} in={
        .h={.version=W32R_VERSION,.op=acquire?W32R_PROFILE_ACQUIRE:W32R_PROFILE_RELEASE,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out;uint32_t used=0;
    uint32_t e=w32_server_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used);
    assert(!e && used==sizeof(out) && out.version==W32R_VERSION);
    return out.error==170 ? -EEXIST : out.error ? -EIO : 0;
}
static void mapped(const char *path,char out[1400])
{ int n=snprintf(out,1400,"%s/C%s",host_root,path);assert(n>0 && n<1400); }
static int nstat(void *ctx,const char *path,struct fm_meta *m)
{ (void)ctx;char p[1400];mapped(path,p);return base->stat_path(base->ctx,p,m); }
static unsigned stop_holder;
static void stop_with_lock(void)
{
    struct fm_meta m;assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&m) && m.size==24);
    assert(!raise(SIGSTOP));
    abort(); /* the parent must SIGKILL this holder */
}
static int nlist(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{ if(stop_holder && !strcmp(path,"/RECYCLED"))stop_with_lock(); (void)ctx;char p[1400];mapped(path,p);return base->list(base->ctx,p,flags,emit,arg); }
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
static void metadata_bytes(const char *leaf,unsigned size,unsigned char value)
{
    char path[FM_PATH];snprintf(path,sizeof(path),"/RECYCLED/%s",leaf);
    int fd=nopen(NULL,path,0);assert(fd>=0);
    unsigned char bytes[128];int got=native.read(native.ctx,fd,bytes,sizeof(bytes));
    assert(got==(int)size);for(unsigned i=0;i<size;i++)assert(bytes[i]==value);
    assert(!native.close(native.ctx,fd));
}
static void metadata_recovery(unsigned windows)
{
    for(unsigned missing=0;missing<2;missing++) {
        host_capacity=1000;
        assert(CreateDirectoryA("C:\\Work",0));
        char content[38];memset(content,'o',37);content[37]=0;
        host_put("C:\\Work\\old.bin",content);
        struct fm_job *j=native_delete("/Work/old.bin");assert(j->state==FM_DONE);destroy(j);
        if(missing) {
            assert(DeleteFileA("C:\\RECYCLED\\INFO2"));
            char path[1400];mapped("/RECYCLED/Dc1.bin",path);
            struct timespec times[2]={{.tv_sec=now_value-1},{.tv_sec=now_value-1}};
            assert(!utimensat(AT_FDCWD,path,times,0));
        }
        /* Residual partial publications are deliberately larger than quota. */
        char residual[101];memset(residual,'m',100);residual[100]=0;
        host_put("C:\\RECYCLED\\desktop.ini",residual);
        for(unsigned i=1;i<32;i++) {
            char path[80];snprintf(path,sizeof(path),"C:\\RECYCLED\\%s.%u",i%2?"INFO2.tmp":"iNfO2.TmP",i);
            host_put(path,residual);
        }
        memset(content,'n',37);host_put("C:\\Work\\new.bin",content);
        host_find_filetime=(uint64_t)(now_value+100+11644473600ll)*10000000ull;
        if(windows)win_delete("C:\\Work\\new.bin");
        else { j=native_delete("/Work/new.bin");assert(j->state==FM_DONE);destroy(j); }
        host_find_filetime=0;
        /* 74 user bytes fit the 100-byte quota. Metadata cannot evict either. */
        metadata_bytes("Dc1.bin",37,'o');metadata_bytes("Dc2.bin",37,'n');
        struct rb_usage usage;assert(!rb_usage(&native,'C',&usage) && usage.items==2 && usage.bytes==74);
        metadata_bytes("desktop.ini",100,'m');
        for(unsigned i=1;i<32;i++) {
            char leaf[32];snprintf(leaf,sizeof(leaf),"%s.%u",i%2?"INFO2.tmp":"iNfO2.TmP",i);
            metadata_bytes(leaf,100,'m');
        }
        /* Empty removes user objects only, even after orphan recovery. */
        j=calloc(1,sizeof(*j));assert(j);assert(!rb_empty_job(j,&native,0));finish(j);
        assert(j->state==FM_DONE && j->completed==2);destroy(j);
        assert(!rb_usage(&native,'C',&usage) && !usage.items && !usage.bytes && !rb_full(&native,0));
        metadata_bytes("desktop.ini",100,'m');
        for(unsigned i=1;i<32;i++) {
            char leaf[32];snprintf(leaf,sizeof(leaf),"%s.%u",i%2?"INFO2.tmp":"iNfO2.TmP",i);
            metadata_bytes(leaf,100,'m');
        }
        clear();
    }
    printf("PASS %s recycle metadata recovery: all 31 alternates excluded, 74/100 user-byte quota preserved, missing INFO2 orphans retained, Empty preserves metadata bytes\n",windows?"Win32":"native");

    /* Prefix lookalikes remain user orphans and must still consume quota. */
    const char *ordinary[]={"INFO2.tmp.0","INFO2.tmp.01","INFO2.tmp.32","INFO2.tmp.310",
        "INFO2.tmp.1x","INFO2.tmp.","INFO2.tmpx","INFO2.bak.1","INFO2.lck.1","desktop.ini.1","notes.txt","D","Dc"};
    assert(CreateDirectoryA("C:\\RECYCLED",0) && CreateDirectoryA("C:\\Work",0));
    for(unsigned i=0;i<sizeof(ordinary)/sizeof(*ordinary);i++) {
        char path[1400],leaf[FM_PATH];snprintf(leaf,sizeof(leaf),"/RECYCLED/%s",ordinary[i]);mapped(leaf,path);
        assert(!fm_write_new(&native,leaf,"1234567890123456789012345678901234567",37));
        struct timespec times[2]={{.tv_sec=now_value-1},{.tv_sec=now_value-1}};
        assert(!utimensat(AT_FDCWD,path,times,0));
    }
    host_sparse("C:\\Work\\new.bin",74);
    host_find_filetime=(uint64_t)(now_value-1+11644473600ll)*10000000ull;
    if(windows)win_delete("C:\\Work\\new.bin");
    else { struct fm_job *j=native_delete("/Work/new.bin");assert(j->state==FM_DONE);destroy(j); }
    host_find_filetime=0;
    for(unsigned i=0;i<sizeof(ordinary)/sizeof(*ordinary);i++) {
        char path[FM_PATH];snprintf(path,sizeof(path),"/RECYCLED/%s",ordinary[i]);struct fm_meta meta;
        assert(nstat(NULL,path,&meta)==-ENOENT);
    }
    struct rb_usage usage;assert(!rb_usage(&native,'C',&usage) && usage.items==1 && usage.bytes==74);
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128);clear();
    printf("PASS %s recycle metadata boundaries: 13 unrelated/prefix-lookalike orphans charged and trimmed\n",windows?"Win32":"native");
}

static unsigned paused;
static void restart_scan(const char *path)
{
    if(strcmp(path,"C:\\RECYCLED\\Dc1\\*"))return;
    host_scan_hook=NULL;
    assert(!raise(SIGSTOP)); /* surviving client resumes after desktop recovery */
}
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
    for(unsigned restart=0;restart<2;restart++) {
    host_capacity=1000000;
    assert(shell_mkdirs("C:\\Work\\old-dir"));host_put("C:\\Work\\old-dir\\leaf.txt","old contents");
    win_delete("C:\\Work\\old-dir");host_put("C:\\Work\\win.txt","Win32 contents");host_put("C:\\Work\\native.txt","native contents");
    if(!restart) {
        host_scan_hook=pause_scan;win_delete("C:\\Work\\win.txt");assert(paused==1 && !host_scan_hook);
    } else {
        pid_t client=fork();assert(client>=0);
        if(!client) { host_scan_hook=restart_scan;win_delete("C:\\Work\\win.txt");_exit(0); }
        int status;assert(waitpid(client,&status,WUNTRACED)==client && WIFSTOPPED(status));
        unsigned char lock[24],after[24],before_info[2048],after_info[2048];
        HANDLE h=CreateFileA("C:\\RECYCLED\\INFO2.lck",0x80000000u,1,0,3,0,0);DWORD bytes=0;
        assert(h!=K32_INVALID && ReadFile(h,lock,24,&bytes,0) && bytes==24 && CloseHandle(h));
        assert(get32(lock+8)==(uint32_t)client);
        unsigned n=read_info(before_info,sizeof(before_info));
        struct fm_meta before,meta;assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&before));
        /* These are the replacement desktop's actual startup helpers. */
        assert(!fm_undo_session_start(&native) && !rb_session_start(&native));
        struct fm_job *blocked=native_delete("/Work/native.txt");
        assert(blocked->state==FM_FAILED && blocked->error==EBUSY);destroy(blocked);
        h=CreateFileA("C:\\RECYCLED\\INFO2.lck",0x80000000u,1,0,3,0,0);bytes=0;
        assert(h!=K32_INVALID && ReadFile(h,after,24,&bytes,0) && bytes==24 && CloseHandle(h));
        assert(!memcmp(lock,after,24) && !nstat(NULL,"/RECYCLED/INFO2.lck",&meta) && meta.ino==before.ino);
        assert(read_info(after_info,sizeof(after_info))==n && !memcmp(before_info,after_info,n));
        assert(GetFileAttributesA("C:\\Work\\native.txt")==128);
        assert(!kill(client,SIGCONT) && waitpid(client,&status,0)==client && WIFEXITED(status) && !WEXITSTATUS(status));
    }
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
    }
    puts("PASS fx-os-fileops cross-API lock: Win32 scan paused at +31s, native contention preserves owner/journal/source, retry preserves both restore records and restores bytes");
    puts("PASS desktop crash restart: surviving Win32 client's lock bytes/inode and INFO2 preserved, contender excluded, both restore records and original bytes survive");
}

static DWORD win_result(const char *path)
{
    char multi[261];size_t n=strlen(path);assert(n<260);memcpy(multi,path,n+1);multi[n+1]=0;
    SHELL_FILEOP op={.operation=3,.from=multi,.flags=0x54};return (DWORD)SHFileOperationA(&op);
}
static void read_lock(unsigned char out[24])
{
    HANDLE h=CreateFileA("C:\\RECYCLED\\INFO2.lck",0x80000000u,1,0,3,0,0);DWORD n=0;
    assert(h!=K32_INVALID && ReadFile(h,out,24,&n,0) && n==24 && CloseHandle(h));
}
static void write_lock(uint32_t pid,uint64_t start,unsigned bytes)
{
    unsigned char p[24]={0};memcpy(p,"CIUKRBL1",8);put32(p+8,pid);put64(p+16,start);
    HANDLE h=CreateFileA("C:\\RECYCLED\\INFO2.lck",0x40000000u,0,0,1,0,0);DWORD n=0;
    assert(h!=K32_INVALID && WriteFile(h,p,bytes,&n,0) && n==bytes && CloseHandle(h));
}
static uint64_t self_start(void)
{
    struct {struct w32r_request h;char empty[2];} in={
        .h={.version=W32R_VERSION,.op=W32R_PROCESS_OWNER,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out;uint32_t n=0;
    assert(!w32_server_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&n) && n==sizeof(out) && !out.error);
    assert(out.key==(uint32_t)getpid());return out.type|((uint64_t)out.count<<32);
}
static void contend(unsigned win,int busy)
{
    if(win)assert(win_result("C:\\Work\\contender.txt")== (busy?170u:0u));
    else {
        struct fm_job *j=native_delete("/Work/contender.txt");
        assert(j->state==(busy?FM_FAILED:FM_DONE));if(busy)assert(j->error==EBUSY && !j->completed);destroy(j);
    }
}
static void check_recovered(void)
{
    unsigned char info[RB_HEADER+3*RB_RECORD];
    assert(read_info(info,sizeof(info))==sizeof(info) && get32(info+8)==3);
    assert(GetFileAttributesA("C:\\Work\\contender.txt")==~0u);
    assert(GetFileAttributesA("C:\\RECYCLED\\INFO2.lck")==~0u);
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==128);
    assert(!strcmp((char *)info+RB_HEADER+2*RB_RECORD,"C:\\Work\\contender.txt"));
    struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *paths[]={"/RECYCLED/Dc3.txt"};
    assert(!rb_restore_job(j,&native,paths,1));finish(j);assert(j->state==FM_DONE);destroy(j);
    HANDLE h=CreateFileA("C:\\Work\\contender.txt",0x80000000u,1,0,3,0,0);char text[32]={0};DWORD n=0;
    assert(h!=K32_INVALID && ReadFile(h,text,sizeof(text)-1,&n,0) && CloseHandle(h) && !strcmp(text,"contender bytes"));
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc3.txt")==~0u);
}
static void stop_win_scan(const char *path)
{ if(!strcmp(path,"C:\\RECYCLED\\*"))stop_with_lock(); }
static void killed_owners(void)
{
    host_capacity=1000000;
    for(unsigned holder=0;holder<2;holder++)for(unsigned win=0;win<2;win++){
        seed(0);host_put("C:\\Work\\contender.txt","contender bytes");
        pid_t child=fork();assert(child>=0);
        if(!child){
            if(holder){host_scan_hook=stop_win_scan;win_delete("C:\\Work\\new.bin");}
            else {stop_holder=1;struct fm_job *j=native_delete("/Work/new.bin");destroy(j);}
            _exit(99);
        }
        int status;assert(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status));
        unsigned char lock[24],after[24],info[2048],later[2048];read_lock(lock);
        assert(!memcmp(lock,"CIUKRBL1",8) && get32(lock+8)==(uint32_t)child);
        unsigned n=read_info(info,sizeof(info));
        struct fm_meta before,meta;assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&before));
        now_value+=100000; /* a stopped live holder cannot lose its lock to age */
        contend(win,1);read_lock(after);
        assert(!memcmp(lock,after,24) && read_info(later,sizeof(later))==n && !memcmp(info,later,n));
        assert(!nstat(NULL,"/RECYCLED/INFO2.lck",&meta) && meta.ino==before.ino && meta.modified==before.modified);
        assert(GetFileAttributesA("C:\\Work\\contender.txt")==128);
        assert(!kill(child,SIGKILL) && waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);
        contend(win,0);check_recovered();
        assert(GetFileAttributesA("C:\\Work\\new.bin")==128);clear();
    }
    puts("PASS owner death: native/Win32 holders SIGSTOP then SIGKILL, both contenders protect live ownership and recover dead ownership, exact restored bytes");
}
static int failed_native_owner(uint32_t pid,uint32_t *actual,uint64_t *start)
{ (void)pid;(void)actual;(void)start;return -EIO; }
static uint32_t failed_win_owner(uint32_t pid,uint64_t *start)
{ (void)pid;(void)start;return 1117; }
static void reused_and_partial(void)
{
    for(unsigned win=0;win<2;win++)for(unsigned variant=0;variant<3;variant++){
        seed(0);host_put("C:\\Work\\contender.txt","contender bytes");
        /* The current PID exists, but the saved generation belongs to a
         * different lifetime. Also cover death in empty/partial publication. */
        write_lock((uint32_t)getpid(),self_start()+(1ull<<32),variant==0?24:variant==1?0:12);
        contend(win,0);check_recovered();clear();
    }
    for(unsigned win=0;win<2;win++){
        seed(0);host_put("C:\\Work\\contender.txt","contender bytes");write_lock((uint32_t)getpid(),self_start(),24);
        unsigned char before[24],after[24];read_lock(before);
        if(win){host_owner_hook=failed_win_owner;assert(win_result("C:\\Work\\contender.txt")==1117);host_owner_hook=NULL;}
        else {fm_undo_owner_hook=failed_native_owner;struct fm_job *j=native_delete("/Work/contender.txt");
            assert(j->state==FM_FAILED && j->error==EIO);destroy(j);fm_undo_owner_hook=NULL;}
        read_lock(after);assert(!memcmp(before,after,24) && GetFileAttributesA("C:\\Work\\contender.txt")==128);
        assert(DeleteFileA("C:\\RECYCLED\\INFO2.lck"));clear();
    }
    puts("PASS PID reuse and errors: both APIs compare all generation bits, recover interrupted publication, refuse unknown liveness without changing owner/source");
}

static void concurrent_recovery(void)
{
    for(unsigned round=0;round<4;round++){
        seed(0);host_put("C:\\Work\\native.txt","native race bytes");host_put("C:\\Work\\win.txt","Win32 race bytes");
        pid_t dead=fork();assert(dead>=0);if(!dead)_exit(0);
        int status;assert(waitpid(dead,&status,0)==dead && WIFEXITED(status));write_lock((uint32_t)dead,0x123456789ull,24);
        int ready[2];assert(!pipe(ready));pid_t children[2];
        for(unsigned win=0;win<2;win++){
            children[win]=fork();assert(children[win]>=0);
            if(!children[win]){
                assert(!close(ready[1]));char go;assert(read(ready[0],&go,1)==1 && !close(ready[0]));
                int done=0;
                for(unsigned tries=0;tries<100 && !done;tries++){
                    if(win){DWORD e=win_result("C:\\Work\\win.txt");assert(!e || e==170);done=!e;}
                    else {struct fm_job *j=native_delete("/Work/native.txt");done=j->state==FM_DONE;
                        assert(done || (j->state==FM_FAILED && j->error==EBUSY));destroy(j);}
                    if(!done){struct timespec delay={.tv_nsec=25000000};nanosleep(&delay,NULL);}
                }
                assert(done);_exit(0);
            }
        }
        assert(!close(ready[0]) && write(ready[1],"go",2)==2 && !close(ready[1]));
        for(unsigned i=0;i<2;i++)assert(waitpid(children[i],&status,0)==children[i] && WIFEXITED(status) && !WEXITSTATUS(status));
        unsigned char info[RB_HEADER+4*RB_RECORD];assert(read_info(info,sizeof(info))==sizeof(info) && get32(info+8)==4);
        unsigned found=0;char stored[2][64];
        for(unsigned i=0;i<4;i++){
            unsigned char *r=info+RB_HEADER+i*RB_RECORD;
            unsigned which=!strcmp((char *)r,"C:\\Work\\native.txt")?0:!strcmp((char *)r,"C:\\Work\\win.txt")?1:2;
            if(which<2){assert(!(found&(1u<<which)));found|=1u<<which;
                snprintf(stored[which],sizeof(stored[which]),"/RECYCLED/Dc%u.txt",get32(r+260));}
        }
        assert(found==3 && GetFileAttributesA("C:\\Work\\native.txt")==~0u && GetFileAttributesA("C:\\Work\\win.txt")==~0u);
        struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *paths[]={stored[0],stored[1]};
        assert(!rb_restore_job(j,&native,paths,2));finish(j);assert(j->state==FM_DONE);destroy(j);
        const char *names[]={"C:\\Work\\native.txt","C:\\Work\\win.txt"},*expected[]={"native race bytes","Win32 race bytes"};
        for(unsigned i=0;i<2;i++){
            HANDLE h=CreateFileA(names[i],0x80000000u,1,0,3,0,0);char text[32]={0};DWORD n=0;
            assert(h!=K32_INVALID && ReadFile(h,text,sizeof(text)-1,&n,0) && CloseHandle(h) && !strcmp(text,expected[i]));
        }
        assert(GetFileAttributesA("C:\\RECYCLED\\INFO2.lck")==~0u);clear();
    }
    puts("PASS concurrent takeover: four native/Win32 process races recover one dead owner, preserve all four records, restore both exact byte sequences");
}
static void session_cleanup(void)
{
    seed(0);write_lock((uint32_t)getpid(),self_start(),24);
    const char *dirs[]={"/mnt","/mnt/d","/mnt/d/RECYCLED","/mnt/z","/mnt/z/RECYCLED"};
    for(unsigned i=0;i<5;i++)assert(!nmkdir(NULL,dirs[i]));
    unsigned char dead[24]={0};memcpy(dead,"CIUKRBL1",8);put32(dead+8,(uint32_t)getpid());put64(dead+16,self_start()+(1ull<<32));
    assert(!fm_write_new(&native,"/mnt/d/RECYCLED/INFO2.lck",dead,sizeof(dead)));
    assert(!fm_write_new(&native,"/mnt/z/RECYCLED/INFO2.lck","old",3));
    assert(!fm_write_new(&native,"/mnt/d/RECYCLED/INFO2","keep",4));
    unsigned char before[2048],after[2048];unsigned n=read_info(before,sizeof(before));
    fm_undo_owner_hook=failed_native_owner;
    assert(rb_session_start(&native)==-EIO);
    struct fm_meta m;assert(!nstat(NULL,"/mnt/d/RECYCLED/INFO2.lck",&m));
    fm_undo_owner_hook=NULL;
    assert(!rb_session_start(&native));
    assert(nstat(NULL,"/mnt/d/RECYCLED/INFO2.lck",&m)==-ENOENT && !nstat(NULL,"/mnt/z/RECYCLED/INFO2.lck",&m) && m.size==3);
    assert(!nstat(NULL,"/mnt/d/RECYCLED/INFO2",&m) && m.size==4);
    unsigned char lock[24];read_lock(lock);assert(get32(lock+8)==(uint32_t)getpid() && get64(lock+16)==self_start());
    assert(read_info(after,sizeof(after))==n && !memcmp(before,after,n));
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==128);
    assert(!rb_session_start(&native));assert(DeleteFileA("C:\\RECYCLED\\INFO2.lck"));clear();
    assert(!nunlink(NULL,"/mnt/z/RECYCLED/INFO2.lck"));
    puts("PASS startup cleanup: dead generation removed, live/unidentified locks retained, failed owner query preserves locks, missing drives tolerated, INFO2/items preserved, idempotent");
}
static int private_context(char drive,uint32_t *uid,int *admin)
{ *admin=host_recycle_uid==1000;*uid=host_recycle_uid;return drive=='C' && host_recycle_managed; }
static void private_bins(void)
{
    host_recycle_managed=1;host_recycle_uid=1000;rb_context_hook=private_context;
    assert(CreateDirectoryA("C:\\Work",0));host_sparse("C:\\Work\\admin.bin",17);
    win_delete("C:\\Work\\admin.bin");
    assert(GetFileAttributesA("C:\\RECYCLER\\u000003e8\\Dc1.bin")!=~0u);
    host_recycle_uid=1001;assert(!rb_full(&native,1u<<2));
    host_sparse("C:\\Work\\standard.bin",23);win_delete("C:\\Work\\standard.bin");
    struct rb_usage usage;assert(!rb_usage(&native,'C',&usage) && usage.items==1 && usage.bytes==23);
    struct fm_job *job=calloc(1,sizeof(*job));assert(job);
    char *stored[]={"/RECYCLER/u000003e9/Dc1.bin"};
    assert(!rb_restore_job(job,&native,stored,1));finish(job);assert(job->state==FM_DONE);destroy(job);
    assert(GetFileAttributesA("C:\\Work\\standard.bin")!=~0u && !rb_full(&native,1u<<2));
    host_recycle_uid=1000;assert(rb_full(&native,1u<<2));
    job=calloc(1,sizeof(*job));assert(job);assert(!rb_empty_job(job,&native,1u<<2));finish(job);
    assert(job->state==FM_DONE && !rb_full(&native,1u<<2));destroy(job);
    host_recycle_error=-5;host_sparse("C:\\Work\\keep.bin",5);
    static const char source[]="C:\\Work\\keep.bin\0";
    SHELL_FILEOP op={.operation=3,.from=source,.flags=0x54};
    assert(SHFileOperationA(&op) && GetFileAttributesA("C:\\Work\\keep.bin")!=~0u);
    host_recycle_error=0;host_recycle_managed=0;rb_context_hook=NULL;
    puts("PASS native/Win32 private bins: shared INFO2 paths, independent uid numbering/quota/icon, original-folder restore, per-user Empty, context failure preserves original");
}
int main(int argc,char **argv)
{
    assert(argc==2 || argc==3);host_init(argv[1]);base=fm_native_vfs();native=*base;
    native.stat_path=nstat;native.list=nlist;native.mkdir=nmkdir;native.rename=nrename;native.unlink=nunlink;
    native.rmdir=nrmdir;native.open=nopen;rb_clock_hook=clock_now;rb_capacity_hook=capacity_of;
    fm_transaction_guard_hook=transaction_guard;
    assert(shell_mkdirs("C:\\system\\settings"));
    if(argc==3) {
        if(!strcmp(argv[2],"private")) { private_bins();host_finish();return 0; }
        assert(!strcmp(argv[2],"metadata-native") || !strcmp(argv[2],"metadata-win32"));
        metadata_recovery(!strcmp(argv[2],"metadata-win32"));host_finish();return 0;
    }
    metadata_recovery(0);metadata_recovery(1);eviction();scan_lock();killed_owners();reused_and_partial();concurrent_recovery();session_cleanup();host_finish();return 0;
}
