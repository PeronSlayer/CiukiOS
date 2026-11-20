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
    ciuki_profile_fini();puts("NetSurf profile: retention, restart, escaping, corrupt input and atomic ENOSPC/rename failure passed");fflush(stdout);return 0;
}
