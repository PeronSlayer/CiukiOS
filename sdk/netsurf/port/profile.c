/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "profile.h"
#include "responsive.h"
/* fx-nsresponsive round 4: saving the history when a page completes reads
 * History.html twice and writes it (up to 1 MB) on the UI thread; every
 * 16th line or entry is a UI slice point (responsive.h; weak, so the host
 * unit tests have none). */
static unsigned profile_slice_lines;
#include "apps/control/profile_lock.h"
#include <pthread.h>
#define HISTORY_MAX 2000
#define PROFILE_FILES 5
static char directory[512], paths[PROFILE_FILES][560];
static const char *names[PROFILE_FILES]={"Choices","Bookmarks.html","History.html","Bookmarks.tmp","Downloads.lst"};
/* Browser area round 3: a list of remembered pages (the live one the UI
 * reads, or the one a background save builds), bounded like History.html. */
struct history_list {
    char *url[HISTORY_MAX];
    uint64_t visited[HISTORY_MAX];
    unsigned count;
    size_t bytes, serial_bytes;
};
static struct history_list live;
static uint64_t pending_visits[HISTORY_MAX];
static uint64_t pending_serial[HISTORY_MAX],next_serial;
static unsigned history_days=20;
void ciuki_profile_history_days(unsigned days) { if(days<=999)history_days=days; }
static char *pending[HISTORY_MAX];
static unsigned pending_count;
static char observed_change[64];
static char observed_clear[96];
static size_t pending_bytes;
static uint64_t profile_now(void) { time_t now=time(NULL);return now>0?(uint64_t)now:0; }
static char clear_marker[96];
static char current_marker[96];
static void list_clear(struct history_list *l)
{
    while(l->count)free(l->url[--l->count]);
    l->bytes=l->serial_bytes=0;
}
static void pending_clear(void)
{
    while(pending_count)free(pending[--pending_count]);
    pending_bytes=0;
}
static void marker_load(char *out,size_t size)
{
    char path[600];snprintf(path,sizeof(path),"%s/History.clear",directory);out[0]=0;
    FILE *f=fopen(path,"r");if(f) { if(!fgets(out,(int)size,f))out[0]=0;fclose(f); }
}
static void marker_read(void) { marker_load(current_marker,sizeof(current_marker)); }
static void marker_sync(void)
{
    marker_read();if(!strcmp(clear_marker,current_marker))return;
    list_clear(&live);pending_clear();strcpy(clear_marker,current_marker);
}
static size_t serial_cost(const char *s)
{
    size_t n=80;
    for(;*s;s++)n+=2*(*s=='&'?5:*s=='"'?6:(*s=='<' || *s=='>')?4:1);
    return n;
}
const char *ciuki_profile_path(const char *name)
{
    for(unsigned i=0;i<PROFILE_FILES;i++)if(!strcmp(name,names[i]))return paths[i];
    return NULL;
}
/* Add (or move to the newest place) one page, dropping the oldest entries
 * beyond the count, URL-byte and serialised-size bounds. */
static int list_add(struct history_list *l,const char *url,uint64_t when)
{
    size_t length=strlen(url);
    if(length>4096) { errno=EFBIG;return -1; }
    char *copy=strdup(url);if(!copy)return -1;
    for(unsigned i=0;i<l->count;i++)if(!strcmp(l->url[i],url)) {
        l->bytes-=strlen(l->url[i])+1;l->serial_bytes-=serial_cost(l->url[i]);free(l->url[i]);
        memmove(l->url+i,l->url+i+1,(l->count-i-1)*sizeof(*l->url));memmove(l->visited+i,l->visited+i+1,(l->count-i-1)*sizeof(*l->visited));l->count--;break;
    }
    size_t cost=serial_cost(url);
    while(l->count && (l->count==HISTORY_MAX || l->bytes+length+1>128*1024 || l->serial_bytes+cost>1024*1024-1024)) {
        l->serial_bytes-=serial_cost(l->url[0]);
        l->bytes-=strlen(l->url[0])+1;free(l->url[0]);
        memmove(l->url,l->url+1,(l->count-1)*sizeof(*l->url));memmove(l->visited,l->visited+1,(l->count-1)*sizeof(*l->visited));l->count--;
    }
    l->visited[l->count]=when;l->url[l->count++]=copy;l->bytes+=length+1;l->serial_bytes+=cost;return 0;
}
/* Browser area round 4: Bookmarks.html as this window last read or wrote it. */
struct file_identity { uint64_t dev, ino, size, mtime_ns; bool present; };
static struct file_identity bookmarks_seen;
static struct ciuki_profile_refresh_stats refresh_stats;
static void identity_of(const char *path,struct file_identity *out)
{
    struct stat st;
    int saved=errno;   /* callers report their own errno */
    memset(out,0,sizeof(*out));
    if(stat(path,&st)) { errno=saved;return; }
    out->present=true;out->dev=(uint64_t)st.st_dev;out->ino=(uint64_t)st.st_ino;out->size=(uint64_t)st.st_size;
    out->mtime_ns=(uint64_t)st.st_mtim.tv_sec*1000000000u+(uint64_t)st.st_mtim.tv_nsec;
    errno=saved;
}
static bool identity_same(const struct file_identity *a,const struct file_identity *b)
{ return a->present==b->present && a->dev==b->dev && a->ino==b->ino && a->size==b->size && a->mtime_ns==b->mtime_ns; }
static int admit(const char *path,size_t max,unsigned max_entries,unsigned *slices);
static int history_import(struct history_list *l,unsigned days,unsigned *slices);
int ciuki_profile_init(const char *path)
{
    if(!path || strlen(path)>=sizeof(directory)) { errno=ENAMETOOLONG;return -1; }
    strcpy(directory,path);
    if(mkdir(path,0700) && errno!=EEXIST)return -1;
    for(unsigned i=0;i<PROFILE_FILES;i++)snprintf(paths[i],sizeof(paths[i]),"%s/%s",path,names[i]);
    struct internet_profile_lock lock;
    if(internet_profile_lock(directory,&lock))return -1;
    marker_read();strcpy(clear_marker,current_marker);
    int result=history_import(&live,history_days,&profile_slice_lines);
    identity_of(paths[1],&bookmarks_seen);
    internet_profile_unlock(&lock);return result;
}
/* A UI slice point (NULL on the save thread, which never slices). */
static void slice(unsigned *slices,unsigned mask) { if(slices)ciuki_turn_quiet_every(slices,mask); }
static int history_import(struct history_list *l,unsigned days,unsigned *slices)
{
    /* History contains only escaped link URLs, one per line. Bounded import
     * rejects incomplete/corrupt records before replacing in-memory state. */
    if(admit(paths[2],1024*1024,HISTORY_MAX,slices)) {
        if(errno==ENOENT)return 0;
        return -1;
    }
    FILE *f=fopen(paths[2],"r"); if(!f)return -1;
    char *line=malloc(65536);if(!line) { fclose(f);return -1; }
    while(fgets(line,65536,f)) {
        slice(slices,15);
        if(strncmp(line,"<p><a href=\"",12))continue;
        char *start=line+12,*end=strchr(start,'"');
        if(!end || (size_t)(end-start)>6*4096) { free(line);fclose(f);errno=EINVAL;return -1; }
        uint64_t now=profile_now(),visited;char *stamp=strstr(end,"data-visited=\"");
        if(stamp) { char *tail;visited=strtoull(stamp+14,&tail,10);if(tail==stamp+14 || *tail!='"') { free(line);fclose(f);errno=EINVAL;return -1; } }
        else visited=now;
        if(now && visited>now)visited=now;
        if(!days || (now>(uint64_t)days*86400 && visited<now-(uint64_t)days*86400))continue;
        *end=0;
        /* Decode exactly the attribute escapes this writer emits. */
        char *read=start,*write=start;
        while(*read) {
            if(!strncmp(read,"&amp;",5)) {*write++='&';read+=5;}
            else if(!strncmp(read,"&quot;",6)) {*write++='"';read+=6;}
            else if(!strncmp(read,"&lt;",4)) {*write++='<';read+=4;}
            else if(!strncmp(read,"&gt;",4)) {*write++='>';read+=4;}
            else *write++=*read++;
        }
        *write=0;
        if(list_add(l,start,visited)) { free(line);fclose(f);return -1; }
    }
    int failed=ferror(f);free(line);if(fclose(f))failed=1;return failed?-1:0;
}
static int admit(const char *path,size_t max,unsigned max_entries,unsigned *slices)
{
    struct stat st;
    if(stat(path,&st))return -1;
    if(st.st_size<0 || (size_t)st.st_size>max) { errno=EFBIG;return -1; }
    FILE *f=fopen(path,"r");if(!f)return -1;
    unsigned entries=0;char *line=malloc(65536);if(!line) { fclose(f);return -1; }
    if(!fgets(line,65536,f) || strncmp(line,"<!DOCTYPE html",14)) { free(line);fclose(f);errno=EINVAL;return -1; }
    while(fgets(line,65536,f)) {
        slice(slices,15);
        if(!strchr(line,'\n') && !feof(f)) { free(line);fclose(f);errno=EINVAL;return -1; }
        for(char *p=line;(p=strstr(p,"href="));p+=5)if(++entries>max_entries) { free(line);fclose(f);errno=EFBIG;return -1; }
    }
    int failed=ferror(f);free(line);if(fclose(f))failed=1;return failed?-1:0;
}
int ciuki_profile_admit(const char *path,size_t max,unsigned max_entries)
{ return admit(path,max,max_entries,&profile_slice_lines); }
/* Replace one profile file atomically and publish a change token; token (64
 * bytes) receives the token written. */
static int replace(const char *name,int (*write_file)(const char *,void *),void *context,unsigned *slices,char *token_out)
{
    const char *path=ciuki_profile_path(name);char temp[600];
    if(!path) { errno=EINVAL;return -1; }
    snprintf(temp,sizeof(temp),"%s.XXXXXX",path);
    int reservation=mkstemp(temp);if(reservation<0)return -1;
    if(close(reservation)) { int e=errno;unlink(temp);errno=e;return -1; }
    if(write_file(temp,context)) { unlink(temp);return -1; }
    /* fx-nsresponsive round 4: each file-system step below (re-read, sync,
     * rename, change notice) starts after a slice point. */
    slice(slices,0);
    /* the download list is small text: a bound on its size, no more (fx-browser2-ui) */
    struct stat listed;
    if(!strcmp(name,"Downloads.lst") && (stat(temp,&listed) || listed.st_size<0 || listed.st_size>64*1024)) { unlink(temp);errno=EFBIG;return -1; }
    if((!strcmp(name,"Bookmarks.html") && admit(temp,512*1024,500,slices)) ||
       (!strcmp(name,"History.html") && admit(temp,1024*1024,HISTORY_MAX,slices))) { unlink(temp);return -1; }
    slice(slices,0);
    int fd=open(temp,O_RDWR);
    if(fd<0) { unlink(temp);return -1; }
    int result=fsync(fd),saved=errno;
    slice(slices,0);
    if(close(fd) && !result) { result=-1;saved=errno; }
    if(!result && rename(temp,path)) { result=-1;saved=errno; }
    if(result)unlink(temp);
    else {
        /* A unique token avoids timestamp granularity and same-size edits.
         * Data is committed first. A notification failure is reported, never
         * followed by a stale rollback of the already committed store. */
        char change[600],next[600];
        slice(slices,0);
        snprintf(change,sizeof(change),"%s/Changed",directory);
        snprintf(next,sizeof(next),"%s/.changed-XXXXXX",directory);
        int notice=mkstemp(next);
        if(notice<0) { result=-1;saved=errno; }
        else {
            const char *token=strrchr(next,'/')+1;
            if(write(notice,token,strlen(token))!=(ssize_t)strlen(token) || fsync(notice)) { result=-1;saved=errno?errno:EIO; }
            if(close(notice) && !result) { result=-1;saved=errno; }
            if(!result && rename(next,change)) { result=-1;saved=errno; }
            if(result)unlink(next);
            else if(token_out)snprintf(token_out,64,"%s",token);
        }
    }
    errno=saved;return result;
}
static void history_wait(void);
static int read_change_token(char token[64]);
int ciuki_profile_replace(const char *name,int (*write_file)(const char *,void *),void *context)
{
    /* Browser area round 4: the caller holds the profile lock (a
     * transaction), so the token before is the store this window saw iff it
     * equals the one it last observed; then its own token is not a change. */
    char before[64],token[64]={0};
    bool own=!read_change_token(before) && !strcmp(before,observed_change);
    int result=replace(name,write_file,context,&profile_slice_lines,token);
    if(!result && own && token[0]) { strcpy(observed_change,token);refresh_stats.own_tokens++; }
    if(!result && !strcmp(name,"Bookmarks.html"))identity_of(paths[1],&bookmarks_seen);
    return result;
}
static int read_change_token(char token[64])
{
    char path[600];snprintf(path,sizeof(path),"%s/Changed",directory);
    memset(token,0,64);
    FILE *f=fopen(path,"r");
    if(!f)return errno==ENOENT?0:-1;
    size_t n=fread(token,1,63,f);
    int error=ferror(f) || !feof(f) || !n;
    if(fclose(f))error=1;
    return error?-1:0;
}
int ciuki_profile_changed(void)
{
    char token[64];
    if(read_change_token(token))return -1;
    marker_read();
    if(!strcmp(token,observed_change) && !strcmp(current_marker,observed_clear))return 0;
    strcpy(observed_change,token);strcpy(observed_clear,current_marker);return 1;
}
/* Rebuild the live list from History.html plus every visit not yet saved. */
static int live_rebuild(void)
{
    list_clear(&live);
    int result=history_import(&live,history_days,&profile_slice_lines);
    if(!result)for(unsigned i=0;i<pending_count;i++)if(list_add(&live,pending[i],pending_visits[i])) { result=-1;break; }
    return result;
}
int ciuki_profile_history_reload(void)
{
    history_wait();
    struct internet_profile_lock lock;if(internet_profile_lock(directory,&lock))return -1;
    /* browser area round 2: the lock and the change marker are file-system
     * steps of their own (7 ms of the T23 model together on the host twin) */
    ciuki_turn_quiet_every(&profile_slice_lines,0);
    marker_sync();
    ciuki_turn_quiet_every(&profile_slice_lines,0);
    int result=live_rebuild();
    int error=errno;internet_profile_unlock(&lock);errno=error;return result;
}
int ciuki_profile_visit(const char *url)
{
    if(!history_days)return 0;
    marker_sync();
    size_t length=strlen(url);
    if(length>4096) { errno=EFBIG;return -1; }
    char *delta=strdup(url);if(!delta)return -1;
    if(list_add(&live,url,profile_now())) { free(delta);return -1; }
    while(pending_count && (pending_count==HISTORY_MAX || pending_bytes+length+1>128*1024)) {
        pending_bytes-=strlen(pending[0])+1;free(pending[0]);
        memmove(pending,pending+1,(HISTORY_MAX-1)*sizeof(*pending));
        memmove(pending_visits,pending_visits+1,(HISTORY_MAX-1)*sizeof(*pending_visits));
        memmove(pending_serial,pending_serial+1,(HISTORY_MAX-1)*sizeof(*pending_serial));pending_count--;
    }
    pending_visits[pending_count]=profile_now();pending_serial[pending_count]=++next_serial;
    pending[pending_count++]=delta;pending_bytes+=length+1;
    return 0;
}
static int escaped(FILE *f,const char *p)
{
    for(;*p;p++) {
        const char *entity=*p=='&'?"&amp;":*p=='<'?"&lt;":*p=='>'?"&gt;":*p=='"'?"&quot;":NULL;
        if(entity?fputs(entity,f)==EOF:fputc((unsigned char)*p,f)==EOF)return -1;
    }
    return 0;
}
struct save_context { const struct history_list *list; unsigned *slices; };
static int save(const char *path,void *context)
{
    const struct save_context *c=context;
    FILE *f=fopen(path,"w");if(!f)return -1;
    int err=fputs("<!DOCTYPE html>\n<title>NetSurf History</title>\n<h1>History</h1>\n",f)==EOF;
    for(unsigned i=0;i<c->list->count && !err;i++)
        err=(slice(c->slices,15),0) || fputs("<p><a href=\"",f)==EOF || escaped(f,c->list->url[i]) || fprintf(f,"\" data-visited=\"%llu\">",(unsigned long long)c->list->visited[i])<0 || escaped(f,c->list->url[i]) || fputs("</a></p>\n",f)==EOF;
    if(fclose(f))err=1;
    return err?-1:0;
}
static int history_write(void)
{
    struct save_context c={&live,&profile_slice_lines};
    return replace("History.html",save,&c,&profile_slice_lines,NULL);
}
int ciuki_profile_history_save(void)
{
    history_wait();
    struct internet_profile_lock lock;if(internet_profile_lock(directory,&lock))return -1;
    marker_sync();
    int result=live_rebuild();
    ciuki_turn_quiet_every(&profile_slice_lines,0);
    if(!result)result=history_write();
    if(!result)pending_clear();
    int error=errno;internet_profile_unlock(&lock);errno=error;return result;
}
/* Browser area round 3 (lead decision 2026-11-20): the save a completed page
 * asks for runs on a thread of its own. On the T23 the profile lock (a
 * directory rename with an fsync'd owner file), the re-read of History.html
 * (up to 1 MB), its rewrite with fsync and rename, and the change notice
 * with its own fsync are disk time the UI thread used to wait for (round 2:
 * the last 12-16 ms turn of a load, the disk's latency on top). The job owns
 * copies: the pending visits at the start (each with its serial), the clear
 * marker, the retention days and the change token this window last saw.
 * The thread takes the lock, imports History.html into its own list, adds
 * the copied visits (none when another window cleared the history since:
 * marker_sync's rule), writes, and reports. The UI thread adopts the result
 * on its next turn (ciuki_profile_history_poll): the new list plus the visits
 * made since the job started, and drops the visits the job saved. A save
 * asked for while one runs is folded into one more job afterwards. Every
 * other profile operation (reload, forget, transactions, the synchronous
 * save at exit) first waits for a running job, so two writers of this
 * process never compete for the lock. When nothing else had changed the
 * profile since this window last looked (the token it last saw is still the
 * current one), the token the job wrote is recorded as seen: the window's
 * own save no longer makes profile_poll reload everything one second later. */
struct history_job {
    pthread_t thread;
    char directory[512],clear_marker[96],observed[64];
    unsigned days,count;
    char **url;
    uint64_t *visited;
    uint64_t serial;                 /* the newest pending visit copied */
    struct history_list list;        /* the result */
    char marker[96],token[64];
    int result,error;
    bool cleared,own_token;
    /* Browser area round 4: a refresh check instead of a save */
    bool refresh,unchanged,bookmarks_changed;
    char observed_clear[96];
    struct file_identity bookmarks_seen,bookmarks_now;
    volatile int done;               /* set (release) by the thread after its last write */
};
static struct history_job *job;
static bool job_again;
static struct ciuki_profile_save_stats save_stats;
static uint64_t mono_us(void)
{
    struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;
}
static uint64_t job_started_us;
static void job_free(struct history_job *j)
{
    for(unsigned i=0;i<j->count;i++)free(j->url[i]);
    free(j->url);free(j->visited);list_clear(&j->list);free(j);
}
static void *job_run(void *context)
{
    struct history_job *j=context;
    struct internet_profile_lock lock;
    char token[64];
    if(internet_profile_lock(j->directory,&lock)) { j->result=-1;j->error=errno;__atomic_store_n(&j->done,1,__ATOMIC_RELEASE);return NULL; }
    marker_load(j->marker,sizeof(j->marker));
    j->cleared=strcmp(j->marker,j->clear_marker)!=0;
    int seen=read_change_token(token);
    bool others=seen || strcmp(token,j->observed)!=0;
    int result=history_import(&j->list,j->days,NULL);
    if(!result && !j->cleared)
        for(unsigned i=0;i<j->count;i++)if(list_add(&j->list,j->url[i],j->visited[i])) { result=-1;break; }
    if(!result) {
        struct save_context c={&j->list,NULL};
        result=replace("History.html",save,&c,NULL,j->token);
    }
    j->own_token=!result && !others;
    j->result=result;j->error=result?errno:0;
    internet_profile_unlock(&lock);
    __atomic_store_n(&j->done,1,__ATOMIC_RELEASE);
    return NULL;
}
/* Browser area round 4: the refresh check (ciuki_profile_refresh_async). */
static void *refresh_run(void *context)
{
    struct history_job *j=context;
    struct internet_profile_lock lock;
    char token[64];
    int seen=read_change_token(token);
    marker_load(j->marker,sizeof(j->marker));
    if(!seen && !strcmp(token,j->observed) && !strcmp(j->marker,j->observed_clear)) {
        j->unchanged=true;__atomic_store_n(&j->done,1,__ATOMIC_RELEASE);return NULL;
    }
    if(internet_profile_lock(j->directory,&lock)) { j->result=-1;j->error=errno;__atomic_store_n(&j->done,1,__ATOMIC_RELEASE);return NULL; }
    /* under the lock: the store as one window sees it */
    int result=read_change_token(j->token);
    if(!result) {
        marker_load(j->marker,sizeof(j->marker));
        result=history_import(&j->list,j->days,NULL);
    }
    identity_of(paths[1],&j->bookmarks_now);
    j->bookmarks_changed=!identity_same(&j->bookmarks_now,&j->bookmarks_seen);
    j->result=result;j->error=result?errno:0;
    internet_profile_unlock(&lock);
    __atomic_store_n(&j->done,1,__ATOMIC_RELEASE);
    return NULL;
}
static unsigned refresh_changes;   /* adopted by a wait, reported by the next poll */
static uint64_t refresh_started_us;
static int refresh_adopt(void)
{
    struct history_job *j=job;
    job=NULL;
    pthread_join(j->thread,NULL);
    uint64_t took=mono_us()-refresh_started_us;
    if(took>refresh_stats.max_us)refresh_stats.max_us=took;
    int result=j->result,error=j->error;
    if(j->unchanged) refresh_stats.unchanged++;
    else if(!result) {
        refresh_stats.adopted++;
        strcpy(observed_change,j->token);strcpy(observed_clear,j->marker);strcpy(current_marker,j->marker);
        /* marker_sync's rule: another window cleared the history */
        if(strcmp(clear_marker,j->marker)) { strcpy(clear_marker,j->marker);pending_clear(); }
        list_clear(&live);live=j->list;memset(&j->list,0,sizeof(j->list));
        for(unsigned i=0;i<pending_count;i++)if(list_add(&live,pending[i],pending_visits[i])) { result=-1;error=errno;break; }
        refresh_changes|=CIUKI_PROFILE_HISTORY_CHANGED;
        if(j->bookmarks_changed) { bookmarks_seen=j->bookmarks_now;refresh_changes|=CIUKI_PROFILE_BOOKMARKS_CHANGED;refresh_stats.bookmarks++; }
    } else refresh_stats.failed++;
    job_free(j);
    errno=error;return result;
}
int ciuki_profile_refresh_async(void)
{
    if(job)return 0;   /* a save or check runs: look again later */
    struct history_job *j=calloc(1,sizeof(*j));
    if(!j)return -1;
    j->refresh=true;
    strcpy(j->directory,directory);strcpy(j->observed,observed_change);strcpy(j->observed_clear,observed_clear);
    j->days=history_days;j->bookmarks_seen=bookmarks_seen;
    pthread_attr_t attr;
    int error=pthread_attr_init(&attr);
    if(!error) {
        (void)pthread_attr_setstacksize(&attr,128*1024);
        error=pthread_create(&j->thread,&attr,refresh_run,j);
        pthread_attr_destroy(&attr);
    }
    if(error) { job_free(j);errno=error;return -1; }
    job=j;refresh_started_us=mono_us();refresh_stats.started++;
    return 0;
}
static int job_start(void);
int ciuki_profile_refresh_poll(unsigned *changes)
{
    *changes=0;
    int result=0;
    if(job && job->refresh && __atomic_load_n(&job->done,__ATOMIC_ACQUIRE))
        result=refresh_adopt()?-1:1;
    if(refresh_changes) { *changes=refresh_changes;refresh_changes=0;if(!result)result=1; }
    /* a save asked for while the check ran */
    if(job_again && !job)(void)job_start();
    return result;
}
void ciuki_profile_refresh_stats_get(struct ciuki_profile_refresh_stats *out) { *out=refresh_stats; }
void ciuki_profile_refresh_ui_time(uint64_t us) { if(us>refresh_stats.ui_max_us)refresh_stats.ui_max_us=us; }
static int job_start(void)
{
    job_again=false;
    if(!history_days || !pending_count) {
        /* nothing to add: the synchronous rules (a zero-day policy empties the file) */
        return pending_count || !history_days ? ciuki_profile_history_save() : 0;
    }
    struct history_job *j=calloc(1,sizeof(*j));
    if(!j)return -1;
    j->url=calloc(pending_count,sizeof(*j->url));j->visited=calloc(pending_count,sizeof(*j->visited));
    if(!j->url || !j->visited) { job_free(j);errno=ENOMEM;return -1; }
    for(unsigned i=0;i<pending_count;i++) {
        if(!(j->url[i]=strdup(pending[i]))) { job_free(j);errno=ENOMEM;return -1; }
        j->count++;j->visited[i]=pending_visits[i];j->serial=pending_serial[i];
    }
    strcpy(j->directory,directory);strcpy(j->clear_marker,clear_marker);strcpy(j->observed,observed_change);
    j->days=history_days;
    pthread_attr_t attr;
    int error=pthread_attr_init(&attr);
    if(!error) {
        (void)pthread_attr_setstacksize(&attr,128*1024);
        error=pthread_create(&j->thread,&attr,job_run,j);
        pthread_attr_destroy(&attr);
    }
    if(error) {
        /* no thread: save on this one, as before */
        job_free(j);save_stats.sync_fallbacks++;
        return ciuki_profile_history_save();
    }
    job=j;job_started_us=mono_us();save_stats.started++;
    return 0;
}
/* Adopt a finished job (the UI thread). */
static int job_adopt(void)
{
    struct history_job *j=job;
    job=NULL;
    pthread_join(j->thread,NULL);
    uint64_t took=mono_us()-job_started_us;
    if(took>save_stats.max_us)save_stats.max_us=took;
    int result=j->result,error=j->error;
    if(!result) {
        save_stats.saved++;
        if(j->cleared) strcpy(clear_marker,j->marker);
        /* The visits the job saved (or that a clear made obsolete) leave the
         * pending list; later ones stay pending and stay in the live list. */
        unsigned keep=0;
        for(unsigned i=0;i<pending_count;i++) {
            if(pending_serial[i]<=j->serial) { pending_bytes-=strlen(pending[i])+1;free(pending[i]);continue; }
            pending[keep]=pending[i];pending_visits[keep]=pending_visits[i];pending_serial[keep]=pending_serial[i];keep++;
        }
        pending_count=keep;
        list_clear(&live);live=j->list;memset(&j->list,0,sizeof(j->list));
        for(unsigned i=0;i<pending_count;i++)if(list_add(&live,pending[i],pending_visits[i])) { result=-1;error=errno;break; }
        if(j->own_token) { strcpy(observed_change,j->token);marker_read();strcpy(observed_clear,current_marker);save_stats.own_tokens++; }
    } else save_stats.failed++;
    job_free(j);
    errno=error;return result;
}
int ciuki_profile_history_save_async(void)
{
    if(job) { job_again=true;save_stats.folded++;return 0; }
    return job_start();
}
int ciuki_profile_history_poll(void)
{
    if(!job || job->refresh || !__atomic_load_n(&job->done,__ATOMIC_ACQUIRE))return 0;
    int result=job_adopt();
    if(job_again && !job) { int again=job_start();if(again && !result)result=again; }
    return result?-1:1;
}
bool ciuki_profile_history_busy(void) { return job!=NULL; }
static void history_wait(void)
{
    if(!job)return;
    save_stats.waits++;
    while(!__atomic_load_n(&job->done,__ATOMIC_ACQUIRE)) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    /* a refresh check's changes are reported by the next refresh_poll */
    if(job->refresh)(void)refresh_adopt();
    else (void)job_adopt();
    /* a folded request is served by the caller's own save or the next visit */
}
void ciuki_profile_save_stats_get(struct ciuki_profile_save_stats *out) { *out=save_stats; }
/* fx-browser2-ui: the Library's History page reads the remembered pages and
 * forgets one. Index 0 is the oldest, count-1 the newest, as stored. */
unsigned ciuki_profile_history_count(void) { return live.count; }
const char *ciuki_profile_history_at(unsigned index,uint64_t *visited)
{
    if(index>=live.count)return NULL;
    if(visited)*visited=live.visited[index];
    return live.url[index];
}
static void history_drop(struct history_list *l,const char *url)
{
    for(unsigned i=0;i<l->count;i++)if(!strcmp(l->url[i],url)) {
        l->bytes-=strlen(l->url[i])+1;l->serial_bytes-=serial_cost(l->url[i]);free(l->url[i]);
        memmove(l->url+i,l->url+i+1,(l->count-i-1)*sizeof(*l->url));memmove(l->visited+i,l->visited+i+1,(l->count-i-1)*sizeof(*l->visited));l->count--;break;
    }
}
int ciuki_profile_history_forget(const char *url)
{
    history_wait();
    struct internet_profile_lock lock;if(!url || internet_profile_lock(directory,&lock))return -1;
    marker_sync();
    /* A visit not yet saved must not come back when the pending list is replayed. */
    for(unsigned i=0;i<pending_count;) {
        if(strcmp(pending[i],url)) { i++;continue; }
        pending_bytes-=strlen(pending[i])+1;free(pending[i]);
        memmove(pending+i,pending+i+1,(pending_count-i-1)*sizeof(*pending));
        memmove(pending_visits+i,pending_visits+i+1,(pending_count-i-1)*sizeof(*pending_visits));
        memmove(pending_serial+i,pending_serial+i+1,(pending_count-i-1)*sizeof(*pending_serial));pending_count--;
    }
    int result=live_rebuild();
    if(!result) { history_drop(&live,url);result=history_write(); }
    if(!result)pending_clear();
    int error=errno;internet_profile_unlock(&lock);errno=error;return result;
}
int ciuki_profile_transaction_begin(struct internet_profile_lock *lock)
{ history_wait();return internet_profile_lock(directory,lock); }
void ciuki_profile_fini(void)
{
    history_wait();
    refresh_changes=0;   /* browser area round 4: a check adopted by the wait */
    list_clear(&live);pending_clear();
    observed_change[0]=0;
    observed_clear[0]=0;
}
