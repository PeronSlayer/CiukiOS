/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "sdk/netsurf/port/profile.h"
#include "apps/control/internet_history.h"
static int writer(const char *path,void *context)
{
    FILE *out=fopen(path,"w");assert(out);fputs(context,out);assert(!fclose(out));return 0;
}
static int failure(const char *path,void *unused)
{ (void)unused;writer(path,"partial");errno=ENOSPC;return -1; }
static int contains(const char *needle)
{
    FILE *f=fopen(ciuki_profile_path("History.html"),"r");if(!f)return 0;
    char line[8192];int found=0;while(fgets(line,sizeof(line),f))if(strstr(line,needle))found=1;
    fclose(f);return found;
}
static uint64_t ms_now(void) { struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u; }
static int poll_done(void)
{
    for(unsigned i=0;i<5000;i++) {
        int r=ciuki_profile_history_poll();
        if(r)return r;
        struct timespec d={.tv_nsec=1000000};nanosleep(&d,NULL);
    }
    return 0;
}
/* Another window holds the profile lock for hold_ms (a live owner: no recovery). */
static pid_t hold_lock(const char *profile,unsigned hold_ms)
{
    int ready[2];assert(!pipe(ready));
    pid_t child=fork();assert(child>=0);
    if(!child) {
        close(ready[0]);struct internet_profile_lock lock;assert(!internet_profile_lock(profile,&lock));
        assert(write(ready[1],"1",1)==1);close(ready[1]);
        struct timespec d={.tv_sec=hold_ms/1000,.tv_nsec=(long)(hold_ms%1000)*1000000L};nanosleep(&d,NULL);
        internet_profile_unlock(&lock);_exit(0);
    }
    close(ready[1]);char c;assert(read(ready[0],&c,1)==1);close(ready[0]);return child;
}
static void reap(pid_t child) { int status;assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status)); }
/* Browser area round 3: the page-completion save runs on a thread of its own. */
static void async_saves(const char *profile)
{
    ciuki_profile_fini();assert(!unlink(ciuki_profile_path("History.html")));assert(!ciuki_profile_init(profile));
    struct ciuki_profile_save_stats st;
    /* 1. a save, adopted on a later poll; the window's own change token is not a change */
    (void)ciuki_profile_changed();
    assert(!ciuki_profile_visit("https://async-a.test/") && !ciuki_profile_history_save_async());
    assert(ciuki_profile_history_busy());
    assert(poll_done()==1 && !ciuki_profile_history_busy() && contains("async-a.test"));
    assert(ciuki_profile_changed()==0);
    ciuki_profile_save_stats_get(&st);assert(st.started==1 && st.saved==1 && st.own_tokens==1);
    /* 2. a visit made while the save runs stays pending and visible, and a
     * second request folds into one more save */
    assert(!ciuki_profile_visit("https://async-b.test/") && !ciuki_profile_history_save_async());
    assert(!ciuki_profile_visit("https://async-c.test/") && !ciuki_profile_history_save_async());
    assert(ciuki_profile_history_count()==3 && !strcmp(ciuki_profile_history_at(2,NULL),"https://async-c.test/"));
    int r;while((r=poll_done())==1 && ciuki_profile_history_busy()) {}
    assert(r==1 && contains("async-b.test") && contains("async-c.test") && ciuki_profile_history_count()==3);
    ciuki_profile_save_stats_get(&st);assert(st.folded==1 && st.started==3 && st.saved==3);
    /* 3. another window cleared the history after this one's last look: the
     * visits made before the clear are not written back (marker_sync's rule) */
    assert(!ciuki_profile_visit("https://before-clear.test/") && !internet_history_clear(profile));
    assert(!ciuki_profile_history_save_async() && poll_done()==1);
    assert(!contains("before-clear.test") && !contains("async-a.test"));
    assert(!ciuki_profile_visit("https://after-clear.test/") && !ciuki_profile_history_save_async() && poll_done()==1);
    assert(contains("after-clear.test") && !contains("before-clear.test"));
    /* 4. the UI thread does not wait for the profile lock: another window
     * holds it for 300 ms. Negative control: the synchronous save (the code
     * before round 3) waits for it on the calling thread. */
    pid_t holder=hold_lock(profile,300);
    assert(!ciuki_profile_visit("https://locked.test/"));
    uint64_t t0=ms_now();assert(!ciuki_profile_history_save_async());uint64_t asked=ms_now()-t0;
    assert(poll_done()==1);uint64_t saved=ms_now()-t0;reap(holder);
    printf("async save while another window holds the lock: call %llu ms, saved after %llu ms\n",(unsigned long long)asked,(unsigned long long)saved);
    assert(asked<50 && saved>=200 && contains("locked.test"));
    holder=hold_lock(profile,300);
    assert(!ciuki_profile_visit("https://locked-sync.test/"));
    t0=ms_now();assert(!ciuki_profile_history_save());uint64_t sync=ms_now()-t0;reap(holder);
    printf("synchronous save (before round 3) while the lock is held: call %llu ms\n",(unsigned long long)sync);
    assert(sync>=200 && contains("locked-sync.test"));
    /* 5. a reload, forget or exit waits for a running save instead of
     * competing for the lock */
    assert(!ciuki_profile_visit("https://wait.test/") && !ciuki_profile_history_save_async());
    assert(!ciuki_profile_history_forget("https://wait.test/") && !ciuki_profile_history_busy() && !contains("wait.test"));
    ciuki_profile_save_stats_get(&st);assert(st.waits>=1 && !st.failed);
    assert(!ciuki_profile_visit("https://exit.test/") && !ciuki_profile_history_save_async());
    ciuki_profile_fini();assert(!ciuki_profile_history_busy() && contains("exit.test"));
    assert(!ciuki_profile_init(profile));
    puts("PASS browser area round 3 history: save on its own thread, adoption with later visits, folded requests, cross-window clear, no UI wait for a held lock (sync control waits), waits before reload/forget/exit");
}
/* Browser area round 4: another window's change is read off the UI thread. */
static int refresh_done(unsigned *changes)
{
    for(unsigned i=0;i<5000;i++) {
        int r=ciuki_profile_refresh_poll(changes);
        if(r)return r;
        struct timespec d={.tv_nsec=1000000};nanosleep(&d,NULL);
    }
    return 0;
}
static int bookmarks_writer(const char *path,void *url)
{
    FILE *out=fopen(path,"w");if(!out)return -1;
    fprintf(out,"<!DOCTYPE html>\n<title>Bookmarks</title>\n<p><a href=\"%s\">saved</a></p>\n",(const char *)url);
    return fclose(out);
}
/* Another window (a process with its own profile state) visits and saves,
 * or replaces the bookmarks. */
static void other_window(const char *profile,const char *visit,const char *bookmark)
{
    pid_t child=fork();assert(child>=0);
    if(!child) {
        ciuki_profile_fini();assert(!ciuki_profile_init(profile));
        if(visit) { assert(!ciuki_profile_visit(visit) && !ciuki_profile_history_save()); }
        if(bookmark) {
            struct internet_profile_lock lock;assert(!ciuki_profile_transaction_begin(&lock));
            assert(!ciuki_profile_replace("Bookmarks.html",bookmarks_writer,(void *)bookmark));internet_profile_unlock(&lock);
        }
        ciuki_profile_fini();_exit(0);
    }
    reap(child);
}
static void async_refresh(const char *profile)
{
    unsigned changes=0;
    struct ciuki_profile_refresh_stats st;
    /* 1. nothing changed since this window last looked */
    (void)ciuki_profile_changed();
    assert(!ciuki_profile_refresh_async() && ciuki_profile_history_busy());
    assert(refresh_done(&changes)==1 && !changes && !ciuki_profile_history_busy());
    ciuki_profile_refresh_stats_get(&st);assert(st.started==1 && st.unchanged==1);
    /* 2. another window's visit: the history changes, the bookmarks do not */
    other_window(profile,"https://other-window.test/",NULL);
    assert(!ciuki_profile_refresh_async() && refresh_done(&changes)==1 && changes==CIUKI_PROFILE_HISTORY_CHANGED);
    int seen=0;for(unsigned i=0;i<ciuki_profile_history_count();i++)if(!strcmp(ciuki_profile_history_at(i,NULL),"https://other-window.test/"))seen=1;
    assert(seen);
    /* 3. another window's bookmarks: both */
    other_window(profile,NULL,"https://bookmarked.test/");
    assert(!ciuki_profile_refresh_async() && refresh_done(&changes)==1 && changes==(CIUKI_PROFILE_HISTORY_CHANGED|CIUKI_PROFILE_BOOKMARKS_CHANGED));
    /* 4. this window's own bookmark save is not a change to reload */
    {
        struct internet_profile_lock lock;assert(!ciuki_profile_transaction_begin(&lock));
        assert(!ciuki_profile_replace("Bookmarks.html",bookmarks_writer,"https://own.test/"));internet_profile_unlock(&lock);
    }
    assert(!ciuki_profile_refresh_async() && refresh_done(&changes)==1 && !changes);
    ciuki_profile_refresh_stats_get(&st);assert(st.own_tokens>=1 && st.bookmarks==1 && !st.failed);
    /* 5. a cross-window clear drops the visits not yet saved */
    assert(!ciuki_profile_visit("https://pending-before-clear.test/") && !internet_history_clear(profile));
    assert(!ciuki_profile_refresh_async() && refresh_done(&changes)==1 && (changes&CIUKI_PROFILE_HISTORY_CHANGED));
    for(unsigned i=0;i<ciuki_profile_history_count();i++)assert(strcmp(ciuki_profile_history_at(i,NULL),"https://pending-before-clear.test/"));
    /* 6. the UI thread does not wait for the profile lock: another window
     * changed the profile and holds the lock for 300 ms. Negative control:
     * the reload before round 4 (change check, transaction lock, history
     * reload on the calling thread) waits for it. */
    other_window(profile,"https://while-locked.test/",NULL);
    pid_t holder=hold_lock(profile,300);
    uint64_t t0=ms_now();assert(!ciuki_profile_refresh_async());uint64_t asked=ms_now()-t0;
    unsigned polls=0;int r;
    for(;;) { uint64_t p0=ms_now();r=ciuki_profile_refresh_poll(&changes);assert(ms_now()-p0<50);polls++;if(r)break;struct timespec d={.tv_nsec=1000000};nanosleep(&d,NULL); }
    uint64_t adopted=ms_now()-t0;reap(holder);
    printf("refresh while another window holds the lock: call %llu ms, adopted after %llu ms (%u polls, each under 50 ms)\n",
           (unsigned long long)asked,(unsigned long long)adopted,polls);
    assert(r==1 && (changes&CIUKI_PROFILE_HISTORY_CHANGED) && asked<50 && adopted>=200);
    other_window(profile,"https://while-locked-sync.test/",NULL);
    holder=hold_lock(profile,300);
    t0=ms_now();
    assert(ciuki_profile_changed()==1);
    struct internet_profile_lock lock;assert(!ciuki_profile_transaction_begin(&lock));internet_profile_unlock(&lock);
    assert(!ciuki_profile_history_reload());
    uint64_t sync=ms_now()-t0;reap(holder);
    printf("synchronous reload (before round 4) while the lock is held: %llu ms on the calling thread\n",(unsigned long long)sync);
    assert(sync>=200);
    /* 7. a save asked for while a check runs is folded and started after it */
    assert(!ciuki_profile_refresh_async() && ciuki_profile_history_busy());
    assert(!ciuki_profile_visit("https://folded-into-check.test/") && !ciuki_profile_history_save_async());
    assert(refresh_done(&changes)==1);
    while(ciuki_profile_history_busy())(void)poll_done();
    assert(contains("folded-into-check.test"));
    ciuki_profile_refresh_stats_get(&st);
    printf("refresh stats: started=%llu unchanged=%llu adopted=%llu bookmarks=%llu failed=%llu own_tokens=%llu max_us=%llu\n",
           (unsigned long long)st.started,(unsigned long long)st.unchanged,(unsigned long long)st.adopted,(unsigned long long)st.bookmarks,
           (unsigned long long)st.failed,(unsigned long long)st.own_tokens,(unsigned long long)st.max_us);
    puts("PASS browser area round 4 profile refresh: another window's change read on a thread of its own, bookmarks re-read only when replaced, own saves not reloaded, cross-window clear, no UI wait for a held lock (sync control waits), a save folded behind a check");
}
int main(int argc,char **argv)
{
    assert(argc==2 && !ciuki_profile_init(argv[1]));
    assert(!ciuki_profile_replace("Choices",writer,"enable_javascript:false\n"));
    assert(ciuki_profile_replace("Choices",failure,NULL)==-1 && errno==ENOSPC);
    char data[64]={0};FILE *f=fopen(ciuki_profile_path("Choices"),"r");assert(f);assert(fgets(data,sizeof(data),f));fclose(f);
    assert(!strcmp(data,"enable_javascript:false\n"));
    for(unsigned i=0;i<2005;i++) { char url[96];snprintf(url,sizeof(url),"file:///Documents/%u.html?a=1&b=2",i);assert(!ciuki_profile_visit(url)); }
    assert(!ciuki_profile_history_save());
    assert(!ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,2000));
    assert(ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,1999)==-1 && errno==EFBIG);
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));assert(!ciuki_profile_history_save());
    f=fopen(ciuki_profile_path("History.html"),"r");assert(f);unsigned links=0;char line[1024];
    while(fgets(line,sizeof(line),f))if(strstr(line,"href=")) { links++;assert(!strstr(line,"/0.html"));assert(strstr(line,"&amp;b=2")); }
    fclose(f);assert(links==2000);
    assert(!unlink(ciuki_profile_path("Choices")));assert(!mkdir(ciuki_profile_path("Choices"),0777));
    assert(ciuki_profile_replace("Choices",writer,"new")==-1); /* failed rename keeps destination */
    assert(!rmdir(ciuki_profile_path("Choices")));
    for(unsigned i=0;i<100;i++) {
        char long_url[4097];memset(long_url,'&',4096);long_url[0]='A'+i%26;long_url[4096]=0;
        assert(!ciuki_profile_visit(long_url));
    }
    assert(!ciuki_profile_history_save());assert(!ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,2000));
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));
    assert(!writer(ciuki_profile_path("History.html"),"<p><a href=\"broken\n"));
    ciuki_profile_fini();assert(ciuki_profile_init(argv[1])==-1 && errno==EINVAL);
    /* fx-browser2-ui: the Library reads the remembered pages and forgets one */
    ciuki_profile_fini();assert(!unlink(ciuki_profile_path("History.html")));assert(!ciuki_profile_init(argv[1]));
    assert(!ciuki_profile_visit("https://a.test/?x=1&y=2") && !ciuki_profile_visit("https://b.test/") && !ciuki_profile_visit("https://c.test/"));
    assert(ciuki_profile_history_count()==3);
    {
        uint64_t when=0;const char *url=ciuki_profile_history_at(2,&when);
        assert(url && !strcmp(url,"https://c.test/") && when>0);
        assert(!ciuki_profile_history_at(3,&when) && !ciuki_profile_history_at(1000,NULL));
    }
    assert(!ciuki_profile_history_forget("https://b.test/"));
    assert(ciuki_profile_history_count()==2 && !strcmp(ciuki_profile_history_at(0,NULL),"https://a.test/?x=1&y=2") && !strcmp(ciuki_profile_history_at(1,NULL),"https://c.test/"));
    {
        FILE *h=fopen(ciuki_profile_path("History.html"),"r");assert(h);char all[2048]={0};size_t n=fread(all,1,sizeof(all)-1,h);fclose(h);all[n]=0;
        assert(!strstr(all,"b.test") && strstr(all,"c.test") && strstr(all,"&amp;y=2"));
    }
    /* a visit not yet saved is forgotten too; an unknown address is not an error */
    assert(!ciuki_profile_visit("https://d.test/") && !ciuki_profile_history_forget("https://d.test/") && !ciuki_profile_history_forget("https://never.test/"));
    assert(ciuki_profile_history_count()==2);
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));assert(!ciuki_profile_history_reload());
    assert(ciuki_profile_history_count()==2 && !strcmp(ciuki_profile_history_at(1,NULL),"https://c.test/"));
    assert(ciuki_profile_history_forget(NULL)==-1);
    /* fx-browser2-ui: the download list is a small text file of the profile, replaced atomically
     * and bounded in size (64 KiB), the previous file kept when the new one is refused */
    {
        const char *path=ciuki_profile_path("Downloads.lst");
        assert(path && strstr(path,"Downloads.lst") && access(path,F_OK)==-1);
        assert(!ciuki_profile_replace("Downloads.lst",writer,"CiukiDownloads 1\n0\t1\t2\ta.txt\t/Documents/a.txt\n"));
        struct stat st;assert(!stat(path,&st) && st.st_size==strlen("CiukiDownloads 1\n0\t1\t2\ta.txt\t/Documents/a.txt\n"));
        char *big=malloc(64*1024+2);assert(big);memset(big,'x',64*1024+1);big[64*1024+1]=0;
        off_t before=st.st_size;
        assert(ciuki_profile_replace("Downloads.lst",writer,big)==-1 && errno==EFBIG);
        assert(!stat(path,&st) && st.st_size==before);
        big[64*1024]=0;assert(!ciuki_profile_replace("Downloads.lst",writer,big));
        assert(!stat(path,&st) && st.st_size==64*1024);
        free(big);
        /* no temporary file is left behind by a refusal */
        char command[700];snprintf(command,sizeof(command),"ls '%s' | grep -c 'Downloads.lst.' >/dev/null",argv[1]);
        assert(system(command)!=0);
    }
    async_saves(argv[1]);
    async_refresh(argv[1]);
    ciuki_profile_fini();puts("NetSurf profile: retention, restart, escaping, corrupt input and atomic ENOSPC/rename failure passed");fflush(stdout);return 0;
}
