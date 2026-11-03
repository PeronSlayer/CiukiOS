/* Real NetSurf HTTPS -> attachment migration -> production UI callbacks/store.
 * Only event/desktop transport and fixture DNS are host seams. GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
#include <dirent.h>
#include <netdb.h>
#include "content/fetch.h"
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
static void callback_checks(void)
{
    const char data[]="Ciuki";
    struct gui_download_window *d=ciuki_download_table.create(fake,NULL);assert(d);seen=true;
    assert(!strcmp(d->store.name,"safe.txt"));
    assert(ciuki_download_table.data(d,data,5)==NSERROR_OK);ciuki_download_table.done(d);
    assert(destroyed==1 && d->store.complete);downloads_poll();assert(ui.dialog.id==SAVE_DOWNLOAD);
    struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};
    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());
    FILE *out=fopen(ui.dialog.text,"wb");assert(out && !fclose(out));
    event(&ui,&save,NULL);assert(d->store.complete && downloads[0]==d);downloads_poll();
    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());assert(!unlink(ui.dialog.text));
    event(&ui,&save,NULL);assert(!downloads[0] && ui.dialog.id==SAVED_DOWNLOAD);
    struct du_event close={.type=DU_EV_DIALOG,.id=SAVED_DOWNLOAD,.index=2};event(&ui,&close,NULL);
    d=ciuki_download_table.create(fake,NULL);assert(d);downloads_poll();assert(ui.dialog.id==DOWNLOAD_PROGRESS);
    struct du_event cancel={.type=DU_EV_DIALOG,.id=DOWNLOAD_PROGRESS,.index=1};event(&ui,&cancel,NULL);
    assert(aborted==1 && destroyed==2 && !downloads[0]);
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.done(d);downloads_poll();
    cancel.id=SAVE_DOWNLOAD;event(&ui,&cancel,NULL);assert(destroyed==3 && !downloads[0]);
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.error(d,"Disconnected");
    assert(destroyed==4 && !downloads[0]);
    assert(!setenv("CIUKI_DOWNLOAD_QUOTA_BYTES","4",1));
    d=ciuki_download_table.create(fake,NULL);assert(d);assert(ciuki_download_table.data(d,data,5)==NSERROR_SAVE_FAILED);
    downloads_poll();assert(destroyed==5 && aborted==2 && !downloads[0]);unsetenv("CIUKI_DOWNLOAD_QUOTA_BYTES");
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
            if(!strcmp(mode,"cancel-save")) {
                struct du_event cancel={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=1};event(&ui,&cancel,NULL);checked=true;
            } else {
                struct du_event save={.type=DU_EV_DIALOG,.id=SAVE_DOWNLOAD,.index=0};
                snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s/result.txt",download_directory());
                if(!strcmp(mode,"duplicate") && !retry) {
                    FILE *out=fopen(ui.dialog.text,"wb");assert(out);assert(fwrite("old",1,3,out)==3 && !fclose(out));
                    event(&ui,&save,NULL);assert(downloads[0] && downloads[0]->store.complete);
                    assert(strstr(du_get(&ui,STATUS)->text,"already exists"));
                    char path[600];snprintf(path,sizeof(path),"%s/result.txt",download_directory());assert(!unlink(path));retry++;
                } else if(!strcmp(mode,"denied") && !retry) {
                    /* A real permission refusal (EACCES), not a missing path. */
                    char sealed[600];snprintf(sealed,sizeof(sealed),"%s/sealed",download_directory());
                    assert(!mkdir(sealed,0555) || errno==EEXIST);
                    char target[640];snprintf(target,sizeof(target),"%s/result.txt",sealed);
                    snprintf(ui.dialog.text,sizeof(ui.dialog.text),"%s",target);event(&ui,&save,NULL);
                    assert(strstr(du_get(&ui,STATUS)->text,"Unable to save"));
                    assert(downloads[0] && downloads[0]->store.complete && !ui.dialog.kind);
                    assert(access(target,F_OK) && errno==ENOENT && !rmdir(sealed));retry++;
                } else {
                    event(&ui,&save,NULL);assert(ui.dialog.id==SAVED_DOWNLOAD && !downloads[0]);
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
{ setvbuf(stdout,NULL,_IOLBF,0);mode=getenv("CIUKI_DOWNLOAD_TEST");assert(mode);int result=__real_main(argc,argv);assert(checked);return result; }
