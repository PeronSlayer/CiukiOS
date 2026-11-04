/* Real NetSurf HTTPS -> attachment migration -> production UI callbacks/store.
 * Only event/desktop transport and fixture DNS are host seams. GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
#include <dirent.h>
#include <netdb.h>
#include "content/fetch.h"
#include "sdk/netsurf/port/net.h"
#include <ciuki/channel.h>
static bool checked,seen,initialised;
static void prepare_ui(nsfb_t *fb)
{
    if(initialised || !fbtk)return;
    static struct ciuki_browser_surface fake;uint8_t *pixels;int stride;
    assert(!nsfb_get_buffer(fb,&pixels,&stride));
    fake.current.back=(uint32_t *)pixels;fake.current.info.width=640;fake.current.info.height=480;
    fake.ready=true;ciuki_chrome_init(&fake);initialised=true;
}
void __wrap_ciuki_browser_present(struct ciuki_browser_surface *s) { (void)s; }
void __real_fetch_send_callback(const fetch_msg *,struct fetch *);
void __wrap_fetch_send_callback(const fetch_msg *message,struct fetch *fetch)
{
    if(fbtk)prepare_ui(fbtk_get_nsfb(fbtk));
    /* Offline replay of a Content-Disposition header through the real core;
     * file fetch remains the transport. HTTPS tests do not use this seam. */
    if(getenv("CIUKI_DOWNLOAD_LOCAL_FILE") && message->type==FETCH_HEADER &&
       message->data.header_or_data.len>=13 && !strncasecmp((const char *)message->data.header_or_data.buf,"Content-Type:",13)) {
        static const uint8_t field[]="Content-Disposition: attachment; filename=\"beta-small.txt\"\r\n";
        fetch_msg header={.type=FETCH_HEADER};header.data.header_or_data.buf=field;header.data.header_or_data.len=sizeof(field)-1;
        __real_fetch_send_callback(&header,fetch);
    }
    __real_fetch_send_callback(message,fetch);
}
static unsigned retry;
static size_t largest;
static const char *mode;
static int fake_context;
static struct download_context *fake=(struct download_context *)&fake_context;
static unsigned destroyed,aborted;
const char *__real_download_context_get_filename(const struct download_context *);
const char *__wrap_download_context_get_filename(const struct download_context *c)
{ return c==fake?"../../safe.txt":__real_download_context_get_filename(c); }
unsigned long long __real_download_context_get_total_length(const struct download_context *);
unsigned long long __wrap_download_context_get_total_length(const struct download_context *c)
{ return c==fake?1024:__real_download_context_get_total_length(c); }
void __real_download_context_destroy(struct download_context *);
void __wrap_download_context_destroy(struct download_context *c)
{ if(c==fake)destroyed++;else __real_download_context_destroy(c); }
void __real_download_context_abort(struct download_context *);
void __wrap_download_context_abort(struct download_context *c)
{ if(c==fake)aborted++;else __real_download_context_abort(c); }
static void drain_workers(void)
{
    for(unsigned tries=0;tries<5000;tries++) {
        bool busy=false;
        for(unsigned i=0;i<4;i++)if(downloads[i] && downloads[i]->task)busy=true;
        downloads_poll();if(!busy)return;
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(!"download worker timed out");
}
/* Hold disk I/O until the UI has pumped input/redraw and cancelled. */
static pthread_mutex_t slow_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t slow_wake=PTHREAD_COND_INITIALIZER;
static int slow_kind,slow_entered,slow_release;
static pthread_t ui_thread;
static void slow_io(int kind)
{
    pthread_mutex_lock(&slow_lock);
    if(slow_kind==kind) {
        assert(!pthread_equal(pthread_self(),ui_thread));
        slow_kind=0;slow_entered=1;pthread_cond_broadcast(&slow_wake);
        while(!slow_release)pthread_cond_wait(&slow_wake,&slow_lock);
    }
    pthread_mutex_unlock(&slow_lock);
}
ssize_t __real_read(int,void *,size_t);
ssize_t __wrap_read(int fd,void *data,size_t size) { slow_io(1);return __real_read(fd,data,size); }
int __real_fsync(int);
int __wrap_fsync(int fd) { slow_io(2);return __real_fsync(fd); }
nserror __real_browser_window_navigate(struct browser_window *,struct nsurl *,struct nsurl *,
    enum browser_window_nav_flags,char *,struct fetch_multipart_data *,struct hlcache_handle *);
nserror __wrap_browser_window_navigate(struct browser_window *bw,struct nsurl *url,struct nsurl *ref,
    enum browser_window_nav_flags flags,char *post,struct fetch_multipart_data *multipart,struct hlcache_handle *parent)
{
    if(mode && !strncmp(mode,"explicit-",9))flags|=BW_NAVIGATE_DOWNLOAD;
    return __real_browser_window_navigate(bw,url,ref,flags,post,multipart,parent);
}
static void slow_save_checks(void)
{
    for(int kind=1;kind<=3;kind++) {
        struct gui_download_window *d=ciuki_download_table.create(fake,NULL);assert(d);
        assert(!ciuki_download_table.data(d,"Ciuki",5));
        if(kind!=3) { ciuki_download_table.done(d);drain_workers();assert(ui.dialog.id==SAVE_DOWNLOAD); }
        pthread_mutex_lock(&slow_lock);slow_kind=kind==1?1:2;slow_entered=slow_release=0;pthread_mutex_unlock(&slow_lock);
        if(kind==3)ciuki_download_table.done(d);
        else {
            snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/slow.txt",download_directory());
            struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};event(&ui,&save,NULL);
        }
        struct timespec end;assert(!clock_gettime(CLOCK_REALTIME,&end));end.tv_sec+=5;
        pthread_mutex_lock(&slow_lock);
        while(!slow_entered)assert(!pthread_cond_timedwait(&slow_wake,&slow_lock,&end));
        pthread_mutex_unlock(&slow_lock);
        for(unsigned turn=0;turn<20;turn++) {
            ciuki_chrome_render();assert(d->task && progress_download==d && ui.dialog.id==DOWNLOAD_PROGRESS);
            struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=20,.value2=20};
            assert(ciuki_chrome_input(&motion));
        }
        struct ciuki_input_event cancel={.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1};
        assert(ciuki_chrome_input(&cancel) && d->cancelling && d->task);
        pthread_mutex_lock(&slow_lock);slow_release=1;pthread_cond_broadcast(&slow_wake);pthread_mutex_unlock(&slow_lock);
        drain_workers();assert(!downloads[0]);
        char destination[600];snprintf(destination,sizeof(destination),"%s/slow.txt",download_directory());
        assert(access(destination,F_OK) && errno==ENOENT);
    }
    puts("PASS UI input/redraw and Escape cancel while copy, destination fsync and staging fsync are stalled");
}
/* Host-only wire replay at the network I/O boundary. The production fetcher,
 * parser, llcache, download migration and dialogs all remain linked. It is
 * deliberately HTTP replay, not evidence of TLS/socket integration. */
int ciuki_channel_pair(int *fds) { return pipe(fds); }
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    (void)m;(void)flags;int f=fcntl(fd,F_GETFL);if(f<0 || fcntl(fd,F_SETFL,f|O_NONBLOCK))return -1;
    return write(fd,"x",1)==1?0:-1;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    (void)flags;int f=fcntl(fd,F_GETFL);if(f<0 || fcntl(fd,F_SETFL,f|O_NONBLOCK))return -1;
    ssize_t n=read(fd,m->data,1);if(n==1)m->length=1;return (int)n;
}
static struct ciuki_job *replay_job;
static size_t replay_size,replay_sent;
static bool replay_headers,replay_chunked,replay_queued;
static bool replay_event(void *context,enum ciuki_http_event event,const void *data,size_t bytes)
{
    struct ciuki_job *job=context;
    return job->callback(job->context,event,data,bytes);
}
bool __real_ciuki_net_start(struct ciuki_net *,struct ciuki_job *);
bool __wrap_ciuki_net_start(struct ciuki_net *net,struct ciuki_job *job)
{
    if(!getenv("CIUKI_DOWNLOAD_REPLAY"))return __real_ciuki_net_start(net,job);
    if(!strcmp(mode,"explicit-queued") && !replay_queued) { replay_queued=true;return false; }
    assert(!replay_job);replay_job=job;job->started=true;
    replay_size=strstr(mode,"empty")?0:32u*1024u*1024u;
    replay_chunked=strstr(mode,"chunked")!=NULL;
    job->http=malloc(sizeof(*job->http));assert(job->http);
    ciuki_http_init(job->http,false,replay_event,job);return true;
}
static bool replay_feed(struct ciuki_job *job,const void *data,size_t bytes)
{
    bool ok=ciuki_http_feed(job->http,data,bytes);
    while(ok && ciuki_http_pending(job->http))ok=ciuki_http_drain(job->http);
    if(!ok) { job->error=job->http->error;job->finished=true;replay_job=NULL; }
    return ok;
}
void __real_ciuki_net_poll(struct ciuki_net *);
void __wrap_ciuki_net_poll(struct ciuki_net *net)
{
    if(!getenv("CIUKI_DOWNLOAD_REPLAY")) { __real_ciuki_net_poll(net);return; }
    struct ciuki_job *job=replay_job;if(!job)return;
    if(job->cancelled) { job->finished=true;replay_job=NULL;return; }
    if(!replay_headers) {
        char header[256];int n=snprintf(header,sizeof(header),"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Disposition: attachment; filename=Ciuki.txt\r\n%s",
            replay_chunked?"Transfer-Encoding: chunked\r\n\r\n":"");
        if(!replay_chunked)n+=snprintf(header+n,sizeof(header)-(size_t)n,"Content-Length: %zu\r\n\r\n",replay_size);
        replay_headers=true;(void)replay_feed(job,header,(size_t)n);return;
    }
    if(replay_sent<replay_size) {
        static char block[4096];memset(block,'C',sizeof(block));
        if(replay_chunked && !replay_feed(job,"1000\r\n",6))return;
        if(!replay_feed(job,block,sizeof(block)))return;
        replay_sent+=sizeof(block);
        if(replay_chunked && !replay_feed(job,"\r\n",2))return;
    } else {
        if(replay_chunked && !replay_feed(job,"0\r\n\r\n",5))return;
        if(!ciuki_http_eof(job->http))job->error=job->http->error;
        job->finished=true;replay_job=NULL;
    }
}
static void *release_slow_disk(void *unused)
{
    (void)unused;struct timespec delay={.tv_nsec=50000000};nanosleep(&delay,NULL);
    pthread_mutex_lock(&slow_lock);slow_release=1;pthread_cond_broadcast(&slow_wake);pthread_mutex_unlock(&slow_lock);
    return NULL;
}
static void shutdown_checks(void)
{
    struct gui_download_window *d=ciuki_download_table.create(fake,NULL);assert(d);
    assert(!ciuki_download_table.data(d,"Ciuki",5));ciuki_download_table.done(d);drain_workers();
    pthread_mutex_lock(&slow_lock);slow_kind=1;slow_entered=slow_release=0;pthread_mutex_unlock(&slow_lock);
    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/shutdown.txt",download_directory());
    struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};event(&ui,&save,NULL);
    pthread_mutex_lock(&slow_lock);
    struct timespec end;assert(!clock_gettime(CLOCK_REALTIME,&end));end.tv_sec+=5;
    while(!slow_entered)assert(!pthread_cond_timedwait(&slow_wake,&slow_lock,&end));
    pthread_mutex_unlock(&slow_lock);
    pthread_t release;assert(!pthread_create(&release,NULL,release_slow_disk,NULL));
    downloads_finish();assert(!pthread_join(release,NULL) && !downloads[0]);
    char destination[600];snprintf(destination,sizeof(destination),"%s/shutdown.txt",download_directory());
    assert(access(destination,F_OK) && errno==ENOENT);
    puts("PASS process teardown reaps cancelled copy and removes partial destination/staging");
}
static void callback_checks(void)
{
    const char data[]="Ciuki";
    struct gui_download_window *d=ciuki_download_table.create(fake,NULL);assert(d);seen=true;
    assert(!strcmp(d->store.name,"safe.txt"));
    assert(ciuki_download_table.data(d,data,5)==NSERROR_OK);ciuki_download_table.done(d);
    drain_workers();assert(destroyed==1 && d->store.complete);downloads_poll();assert(ui.dialog.id==SAVE_DOWNLOAD);
    struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};
    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());
    FILE *out=fopen(ui.dialog.text,"wb");assert(out && !fclose(out));
    event(&ui,&save,NULL);drain_workers();assert(d->store.complete && downloads[0]==d);downloads_poll();
    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());assert(!unlink(ui.dialog.text));
    event(&ui,&save,NULL);drain_workers();assert(!downloads[0] && ui.dialog.id==SAVED_DOWNLOAD);
    struct du_event close={.type=DU_EV_DIALOG,.id=SAVED_DOWNLOAD,.index=2};event(&ui,&close,NULL);
    d=ciuki_download_table.create(fake,NULL);assert(d);downloads_poll();assert(ui.dialog.id==DOWNLOAD_PROGRESS);
    struct du_event cancel={.type=DU_EV_DIALOG,.id=DOWNLOAD_PROGRESS,.index=1};event(&ui,&cancel,NULL);
    assert(aborted==1 && destroyed==2 && !downloads[0]);
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.done(d);drain_workers();downloads_poll();
    cancel.id=SAVE_DOWNLOAD;event(&ui,&cancel,NULL);assert(destroyed==3 && !downloads[0]);
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.error(d,"Disconnected");
    assert(destroyed==4 && !downloads[0]);
    assert(!setenv("CIUKI_DOWNLOAD_QUOTA_BYTES","4",1));
    d=ciuki_download_table.create(fake,NULL);assert(d);assert(ciuki_download_table.data(d,data,5)==NSERROR_SAVE_FAILED);
    downloads_poll();assert(destroyed==5 && aborted==2 && !downloads[0]);unsetenv("CIUKI_DOWNLOAD_QUOTA_BYTES");
    slow_save_checks();shutdown_checks();
}
void *__real_realloc(void *,size_t);
void *__wrap_realloc(void *p,size_t bytes)
{ if(seen && bytes>largest)largest=bytes;return __real_realloc(p,bytes); }
/* Host clock seam (weak in tls.c): without a qualified RTC every HTTPS fetch
 * stops at tls=clock before connecting, the error page replaces the
 * attachment and no download callback ever runs. stack_fixture.c and the
 * TLS host tests supply the same answer. */
bool ciuki_host_clock_rtc(void) { return true; }
int __real_getaddrinfo(const char *,const char *,const struct addrinfo *,struct addrinfo **);
int __wrap_getaddrinfo(const char *host,const char *service,const struct addrinfo *hints,struct addrinfo **out)
{ return __real_getaddrinfo(!strcmp(host,"fixture.test")?"127.0.0.1":host,service,hints,out); }
static void no_temporary(void)
{
    DIR *dir=opendir(download_directory());assert(dir);struct dirent *entry;
    while((entry=readdir(dir)))assert(strncmp(entry->d_name,".netsurf-",9));closedir(dir);
}
/* Fail fast instead of idling until the harness timeout: a document shown in
 * the window before any download existed (the test profile's one page report,
 * e.g. about:query/fetcherror after tls=clock) means the attachment never
 * reached the download callbacks; nothing later can complete the mode. The
 * 60 s bound is the browser's own budget, well inside the 90 s caller limit. */
static void fail_fast(void)
{
    static struct timespec start;struct timespec now;
    if(!start.tv_sec)clock_gettime(CLOCK_MONOTONIC,&start);
    clock_gettime(CLOCK_MONOTONIC,&now);
    const char *why=NULL;
    if(!checked && !seen && test_reported)why="a document replaced the attachment before any download callback";
    else if(!checked && now.tv_sec-start.tv_sec>60)why="no terminal download state within 60 s";
    if(!why)return;
    fprintf(stderr,"FAIL production download callbacks/dialogs %s: %s (seen=%d progress=%d saving=%d dialog=%d fetches=%u)\n",
            mode,why,seen,progress_download!=NULL,saving_download!=NULL,(int)ui.dialog.id,test_seen_count);
    fflush(NULL);_exit(3);
}
bool __wrap_nsfb_event(nsfb_t *fb,nsfb_event_t *e,int timeout)
{
    (void)timeout;
    if(window_list)prepare_ui(fb);
    for(unsigned i=0;i<4;i++)if(downloads[i])seen=true;
    if(strcmp(mode,"callbacks"))fail_fast();
    if(initialised && !checked) {
        if(!strcmp(mode,"callbacks")) { callback_checks();no_temporary();checked=true;puts("PASS production callback table, Save retry/duplicate, progress and completed Cancel, disconnect, quota failure and temporary cleanup"); }
        downloads_poll();
        if(progress_download && !strcmp(mode,"cancel")) {
            struct du_event cancel={.type=DU_EV_DIALOG,.id=DOWNLOAD_PROGRESS,.index=1};
            event(&ui,&cancel,NULL);checked=true;
        } else if(!checked && saving_download && ui.dialog.id==SAVE_DOWNLOAD) {
            assert(ui.dialog.kind==DU_DLG_SAVE && saving_download->store.complete);
            if(!strcmp(mode,"cancel-save") || !strcmp(mode,"empty-cancel") || !strcmp(mode,"empty-chunked-cancel")) {
                struct du_event cancel={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=1};event(&ui,&cancel,NULL);checked=true;
            } else {
                struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};
                snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());
                if(!strcmp(mode,"duplicate") && !retry) {
                    FILE *out=fopen(ui.dialog.text,"wb");assert(out);assert(fwrite("old",1,3,out)==3 && !fclose(out));
                    event(&ui,&save,NULL);drain_workers();assert(downloads[0] && downloads[0]->store.complete);
                    assert(strstr(du_get(&ui,STATUS)->text,"already exists"));
                    char path[600];snprintf(path,sizeof(path),"%s/result.txt",download_directory());assert(!unlink(path));retry++;
                } else if(!strcmp(mode,"denied") && !retry) {
                    /* A real permission refusal (EACCES), not a missing path. */
                    char sealed[600];snprintf(sealed,sizeof(sealed),"%s/sealed",download_directory());
                    assert(!mkdir(sealed,0555) || errno==EEXIST);
                    char target[640];snprintf(target,sizeof(target),"%s/result.txt",sealed);
                    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s",target);event(&ui,&save,NULL);drain_workers();
                    assert(strstr(du_get(&ui,STATUS)->text,"Unable to save"));
                    assert(downloads[0] && downloads[0]->store.complete && ui.dialog.id==SAVE_DOWNLOAD);
                    assert(access(target,F_OK) && errno==ENOENT && !rmdir(sealed));retry++;
                } else {
                    event(&ui,&save,NULL);drain_workers();assert(ui.dialog.id==SAVED_DOWNLOAD && !downloads[0]);
                    struct du_event close={.type=DU_EV_DIALOG,.id=SAVED_DOWNLOAD,.index=2};event(&ui,&close,NULL);checked=true;
                }
            }
        } else if(seen && !downloads[0] && !strcmp(mode,"truncated"))checked=true;
        if(checked) {
            no_temporary();assert(largest<=128*1024);
            printf("PASS production download callbacks/dialogs %s; largest streaming realloc=%zu\n",mode,largest);
        }
    }
    memset(e,0,sizeof(*e));
    if(checked) { active=false;e->type=NSFB_EVENT_CONTROL;e->value.controlcode=NSFB_CONTROL_QUIT;return true; }
    return false;
}
int __real_main(int,char **);
int __wrap_main(int argc,char **argv)
{ ui_thread=pthread_self();setvbuf(stdout,NULL,_IOLBF,0);mode=getenv("CIUKI_DOWNLOAD_TEST");assert(mode);int result=__real_main(argc,argv);assert(checked);return result; }
