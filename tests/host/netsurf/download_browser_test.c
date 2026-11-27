/* Real NetSurf HTTPS -> attachment migration -> production UI callbacks/store.
 * Only event/desktop transport and fixture DNS are host seams. GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
#include <dirent.h>
#include <netdb.h>
#include <stdarg.h>
#include "content/fetch.h"
#include "sdk/netsurf/port/net.h"
#include <ciuki/channel.h>
#include <ciuki/media.h>
static bool checked,seen,initialised;
static void no_temporary(void);
ssize_t __real_write(int,const void *,size_t);
ssize_t __wrap_write(int fd,const void *data,size_t bytes)
{
    /* Observe at publication time: the acceptance runner can stop the VM
     * on this write, before this callback executes another instruction. */
    if(fd==2 && bytes<512) {
        char line[512];memcpy(line,data,bytes);line[bytes]=0;
        if(strstr(line,"download event=transport-error") || strstr(line,"download event=cancel phase=save"))
            no_temporary();
    }
    return __real_write(fd,data,bytes);
}
static unsigned media_queries;
static bool media_rejected;
int __real_open(const char *,int,...);
int __wrap_open(const char *path,int flags,...)
{
    if(!strcmp(path,"/dev/media"))return __real_open("/dev/null",flags);
    mode_t permissions=0;
    if(flags&O_CREAT) { va_list args;va_start(args,flags);permissions=va_arg(args,int);va_end(args); }
    return __real_open(path,flags,permissions);
}
int ciuki_devctl(int fd,uint32_t op,void *buffer,uint32_t size)
{
    (void)fd;
    if(op==MEDIA_GET_STATE) {
        /* The shared file picker polls Places while testing Save/Open.
         * This fixture has no removable media; both snapshot reads agree. */
        const struct ciuki_media_state empty={.version=CIUKI_MEDIA_VERSION,.size=sizeof(empty)};
        assert(size==sizeof(empty));
        memcpy(buffer,&empty,sizeof(empty));
        return 0;
    }
    /* The proxy prompt asks for the network state; this fixture has no stack. */
    if(op==NET_GET_STATE) { errno=ENODEV;return -1; }
    assert(op==MEDIA_GET_SPACE && size==sizeof(struct ciuki_media_space));
    struct ciuki_media_space *space=buffer;
    assert(space->version==CIUKI_MEDIA_VERSION && space->size==size);
    /* Native media_dev.c validates indices and zeroed output fields. Host
     * statvfs alone cannot catch img17's ASCII 'C' (67) request. */
    if(space->drive>=26 || space->flags || space->cluster_bytes || space->total_clusters || space->free_clusters || space->reserved) {
        fprintf(stderr,"[host] MEDIA_GET_SPACE drive=%u status=EINVAL\n",space->drive);
        media_rejected=true;errno=EINVAL;return -1;
    }
    if(!media_queries++)fprintf(stderr,"[host] MEDIA_GET_SPACE drive=%u status=OK\n",space->drive);
    assert(space->drive==2);
    space->cluster_bytes=4096;space->total_clusters=space->free_clusters=262144;return 0;
}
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
static bool opening_file;
static char opened_file[1024];
const char *__real_download_context_get_filename(const struct download_context *);
const char *__wrap_download_context_get_filename(const struct download_context *c)
{ return c==fake?"../../safe.txt":__real_download_context_get_filename(c); }
unsigned long long __real_download_context_get_total_length(const struct download_context *);
unsigned long long __wrap_download_context_get_total_length(const struct download_context *c)
{ return c==fake?1024:__real_download_context_get_total_length(c); }
void __real_download_context_destroy(struct download_context *);
void __wrap_download_context_destroy(struct download_context *c)
{ if(c==fake)destroyed++;else __real_download_context_destroy(c); }
/* download_create asks the context URL for the security-zone check (cp
 * INTERNET_DOWNLOAD); the fake context answers with a real fixture URL. */
struct nsurl *__real_download_context_get_url(const struct download_context *);
struct nsurl *__wrap_download_context_get_url(const struct download_context *c)
{
    static nsurl *url;
    if(c!=fake)return __real_download_context_get_url(c);
    if(!url)assert(nsurl_create("http://fixture.test/dl/callbacks",&url)==NSERROR_OK);
    return url;
}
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
/* fx-dlcancel: the stream the keyboard produces. The kernel queues the key's
 * unshifted character as TEXT right after every make, a typematic repeat
 * included, whatever modifier is down (i8042.c key_emit), and the desktop
 * routes both to the focused window (apps/desktop/input.c). */
static void download_make(unsigned code,int value)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=value};
    assert(ciuki_chrome_input(&e));
    uint32_t ch=du_keymap(DU_LAYOUT_US,code,0);
    if(ch>=32 && ch!=127) { struct ciuki_input_event t={.type=CIUKI_INPUT_TEXT,.code=(int)ch};(void)ciuki_chrome_input(&t); }
}
static void download_break(unsigned code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=0};
    (void)ciuki_chrome_input(&e);
}
static void download_key(unsigned code)
{ download_make(code,1);download_break(code); }
static void download_chord(unsigned modifier,unsigned code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)modifier,.value=1};
    (void)ciuki_chrome_input(&e);download_key(code);e.value=0;(void)ciuki_chrome_input(&e);
}
/* fx-dlcancel: the character of a key belongs to the control that had the keyboard when the key went down
 * (Windows: TranslateMessage posts WM_CHAR to the window of the WM_KEYDOWN; an accelerator's WM_KEYDOWN is
 * never translated), and the keys that are down stay down when a dialog opens. Every way a key opens a dialog
 * of the chrome with a text field, with the stream the keyboard produces. */
static void chord_text_checks(void)
{
    struct ciuki_input_event control={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};
    struct ciuki_input_event alt={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LALT,.value=1};
    assert(!ui.dialog.kind && !library);
    /* Ctrl stays down after Ctrl+J: the typematic repeats of J and a further Ctrl+A are chords in the dialog */
    (void)ciuki_chrome_input(&control);
    download_make(0x24,1);
    assert(library && ui.dialog.id==LIBRARY_DIALOG && ciuki_chrome_ui_library_focus(&ui)==LIB_SEARCH);
    assert((ui.modifiers&DU_CTRL) && ui.keys[DU_KEY_LCTRL]);     /* the dialog did not release the key */
    download_make(0x24,2);download_make(0x24,2);download_break(0x24);
    assert(!ciuki_chrome_ui_library_query(&ui)[0]);
    download_key(0x1e);                                          /* Ctrl+A: Select All, no "a" */
    assert(!ciuki_chrome_ui_library_query(&ui)[0]);
    control.value=0;(void)ciuki_chrome_input(&control);
    assert(!(ui.modifiers&DU_CTRL) && !ui.keys[DU_KEY_LCTRL]);
    download_key(0x1f);                                          /* released: "s" is text for the Search field */
    assert(!strcmp(ciuki_chrome_ui_library_query(&ui),"s"));
    library_close();assert(!library && !ui.dialog.kind);
    /* Ctrl+B and Ctrl+H open the same panel on its other pages; Ctrl+O the file dialog with its name field */
    download_chord(DU_KEY_LCTRL,0x30);
    assert(library && library->page==CIUKI_LIB_BOOKMARKS && !ciuki_chrome_ui_library_query(&ui)[0]);
    library_close();
    download_chord(DU_KEY_LCTRL,0x23);
    assert(library && library->page==CIUKI_LIB_HISTORY && !ciuki_chrome_ui_library_query(&ui)[0]);
    library_close();
    download_chord(DU_KEY_LCTRL,0x18);
    assert(ui.dialog.id==OPEN && ui.dialog.kind==DU_DLG_OPEN && ui.dialog.focus>=0);
    assert(ui.dialog.items[ui.dialog.focus].kind==DU_EDIT && !ui.dialog.items[ui.dialog.focus].text[0]);
    du_dialog_close(&ui);assert(!ui.dialog.kind);
    /* a dialog's access key that opens a dialog above it: Alt+F is New folder, whose name stays as offered */
    download_chord(DU_KEY_LCTRL,0x30);assert(library && ui.dialog.id==LIBRARY_DIALOG);
    (void)ciuki_chrome_input(&alt);download_key(0x21);alt.value=0;(void)ciuki_chrome_input(&alt);
    assert(ui.dialog.id==LIB_NAME_DIALOG && ui.dialog.focus>=0 && ui.dialog.items[ui.dialog.focus].kind==DU_EDIT);
    assert(!strcmp(ui.dialog.items[ui.dialog.focus].text,"New folder"));
    download_key(0x21);                                          /* typed afterwards, it replaces the offered name */
    assert(!strcmp(ui.dialog.items[ui.dialog.focus].text,"f"));
    download_key(DU_KEY_ESC);assert(ui.dialog.id==LIBRARY_DIALOG && library);
    /* no modifier at all: Space presses the focused New folder button; the space is the button's, not the name's */
    ui.dialog.focus=16;assert(ui.dialog.items[16].id==LIB_NEW_FOLDER && !ui.dialog.items[16].hidden && !ui.dialog.items[16].disabled);
    download_key(0x39);
    assert(ui.dialog.id==LIB_NAME_DIALOG && ui.dialog.focus>=0 && ui.dialog.items[ui.dialog.focus].kind==DU_EDIT);
    assert(!strcmp(ui.dialog.items[ui.dialog.focus].text,"New folder"));
    download_key(DU_KEY_ESC);assert(ui.dialog.id==LIBRARY_DIALOG && library);
    library_close();assert(!library && !ui.dialog.kind);
    /* Space on the panel's own Close button closes it; the space is the button's and is not routed to the page
     * (where Space scrolls); the page's own keys and characters still are (false: not the chrome's) */
    download_chord(DU_KEY_LCTRL,0x30);assert(library && ui.dialog.id==LIBRARY_DIALOG && !toolbar_keys);
    ui.dialog.focus=0;assert(ui.dialog.buttons==1 && ui.dialog.items[0].kind==DU_BUTTON);
    struct ciuki_input_event space={.type=CIUKI_INPUT_KEY,.code=0x39,.value=1},space_text={.type=CIUKI_INPUT_TEXT,.code=' '};
    assert(ciuki_chrome_input(&space) && !ui.dialog.kind && !library);
    assert(ciuki_chrome_input(&space_text));
    space.value=0;(void)ciuki_chrome_input(&space);
    struct ciuki_input_event page_key={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1},page_text={.type=CIUKI_INPUT_TEXT,.code='a'};
    assert(!ciuki_chrome_input(&page_key) && !ciuki_chrome_input(&page_text));
    page_key.value=0;assert(!ciuki_chrome_input(&page_key));
    /* a dialog that opens by itself between a key and its character (a finished download's Save dialog, a
     * proxy prompt): the character was for the address box and is not the new dialog's */
    bool keys=toolbar_keys;int focus=ui.focus;
    focus_address();assert(toolbar_keys && du_focused(&ui)==URL);
    char address[DU_TEXT_MAX];snprintf(address,sizeof(address),"%s",du_get(&ui,URL)->text);
    struct ciuki_input_event x={.type=CIUKI_INPUT_KEY,.code=0x2d,.value=1},xt={.type=CIUKI_INPUT_TEXT,.code='x'};
    assert(ciuki_chrome_input(&x));
    du_input_box(&ui,PROXY_USER,"Proxy authentication","Proxy user:","");
    assert(ui.dialog.id==PROXY_USER && ui.dialog.focus>=0 && ui.dialog.items[ui.dialog.focus].kind==DU_EDIT);
    assert(ciuki_chrome_input(&xt) && !ui.dialog.items[ui.dialog.focus].text[0]);
    x.value=0;(void)ciuki_chrome_input(&x);
    download_key(0x2d);assert(!strcmp(ui.dialog.items[ui.dialog.focus].text,"x"));   /* its own key types */
    du_dialog_finish(&ui,1,NULL);assert(!ui.dialog.kind && !proxy_prompt);
    assert(!strcmp(du_get(&ui,URL)->text,address));
    toolbar_keys=keys;ui.focus=focus;
    puts("PASS a key that opens or closes a dialog keeps its character out of the dialog's text field and of the page, and the held keys down: Ctrl+J/B/H/O, typematic repeat, Alt+F, Space, a dialog opened between key and character");
}
/* Exercise the real toolkit completion contract: it closes the file dialog
 * before delivering DU_EV_DIALOG, and carries the path in event.text. */
static void submit_download(const char *path)
{
    assert(ui.dialog.id==SAVE_DOWNLOAD && ui.dialog.kind==DU_DLG_SAVE);
    assert(ui.dialog.focus>=0 && ui.dialog.items[ui.dialog.focus].kind==DU_EDIT);
    if(path) {
        struct ciuki_input_event control={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};
        (void)ciuki_chrome_input(&control);download_key(0x1e);
        control.value=0;(void)ciuki_chrome_input(&control);
        for(const char *p=path;*p;p++) {
            struct ciuki_input_event e={.type=CIUKI_INPUT_TEXT,.code=(unsigned char)*p};
            assert(ciuki_chrome_input(&e));
        }
        assert(!strcmp(ui.dialog.items[ui.dialog.focus].text,path));
    }
    download_key(DU_KEY_ENTER);
    assert(!saving_download && downloads[0] && downloads[0]->task);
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
    if(opening_file) { snprintf(opened_file,sizeof(opened_file),"%s",nsurl_access(url));return NSERROR_OK; }
    if(mode && !strncmp(mode,"fixture-",8))assert(!(flags&BW_NAVIGATE_DOWNLOAD));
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
            char path[560];snprintf(path,sizeof(path),"%s/slow.txt",download_directory());
            submit_download(path);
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
static FILE *replay_wire;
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
    const char *wire=getenv("CIUKI_DOWNLOAD_WIRE");
    if(wire) { replay_wire=fopen(wire,"rb");assert(replay_wire); }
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
    if(job->cancelled) {
        if(replay_wire) { assert(!fclose(replay_wire));replay_wire=NULL; }
        job->finished=true;replay_job=NULL;return;
    }
    if(replay_wire) {
        /* Exact acceptance fixture response, including quoted filename and
         * body. Exercise both a single network read and bytewise delivery. */
        unsigned char buffer[4096];
        size_t bytes=fread(buffer,1,strstr(mode,"fragmented")?1:sizeof(buffer),replay_wire);
        assert(!ferror(replay_wire));
        if(bytes) { (void)replay_feed(job,buffer,bytes);return; }
        assert(!fclose(replay_wire));replay_wire=NULL;
        if(!ciuki_http_eof(job->http))job->error=job->http->error;
        job->finished=true;replay_job=NULL;return;
    }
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
    char path[560];snprintf(path,sizeof(path),"%s/shutdown.txt",download_directory());
    submit_download(path);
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
    /* These adjacent consumers have the same close-before-event contract. */
    du_input_box(&ui,PROXY_USER,"Proxy authentication","Proxy user:","");
    du_dialog_finish(&ui,0,"fixture-user");
    assert(proxy_prompt==PROXY_PASSWORD && !strcmp(proxy_user,"fixture-user"));
    du_dialog_finish(&ui,1,NULL);assert(!proxy_prompt && !proxy_user[0]);
    char local[560];snprintf(local,sizeof(local),"%s/page.html",download_directory());
    assert(!du_file_dialog(&ui,OPEN,0,"Open local page",download_directory(),"",NULL,NULL));
    opening_file=true;du_dialog_finish(&ui,0,local);opening_file=false;
    nsurl *expected=NULL;assert(netsurf_path_to_nsurl(local,&expected)==NSERROR_OK);
    assert(!strcmp(opened_file,nsurl_access(expected)));nsurl_unref(expected);
    const char data[]="Ciuki";
    struct gui_download_window *d=ciuki_download_table.create(fake,NULL);assert(d);seen=true;
    assert(!strcmp(d->store.name,"safe.txt"));
    assert(ciuki_download_table.data(d,data,5)==NSERROR_OK);ciuki_download_table.done(d);
    drain_workers();assert(destroyed==1 && d->store.complete);downloads_poll();assert(ui.dialog.id==SAVE_DOWNLOAD);
    char path[560];snprintf(path,sizeof(path),"%s/result.txt",download_directory());
    FILE *out=fopen(path,"wb");assert(out && !fclose(out));
    submit_download(path);drain_workers();assert(d->store.complete && downloads[0]==d);downloads_poll();
    assert(!unlink(path));
    submit_download(path);drain_workers();assert(!downloads[0] && ui.dialog.id==SAVED_DOWNLOAD);
    struct du_event close={.type=DU_EV_DIALOG,.id=SAVED_DOWNLOAD,.index=2};event(&ui,&close,NULL);
    /* fx-browser2-ui: a download that is still arriving has no modal dialog; the Downloads page of
     * the Library lists it with its progress and cancels it */
    d=ciuki_download_table.create(fake,NULL);assert(d);downloads_poll();
    assert(!ui.dialog.kind && !progress_download);
    assert(ciuki_download_table.data(d,data,5)==NSERROR_OK);
    download_chord(DU_KEY_LCTRL,0x24); /* Ctrl+J, as acceptance */
    assert(library && ui.dialog.id==LIBRARY_DIALOG && library->page==CIUKI_LIB_DOWNLOADS);
    /* fx-dlcancel (acc-t23 beta-download-cancel, image 97a4e40b): the chord that opens the Library is a
     * command; its "j" is not typed into the Search field the Library opens with, where it filtered the
     * live row away at the next progress refresh and left Down and Delete without a row */
    assert(ciuki_chrome_ui_library_focus(&ui)==LIB_SEARCH && !ciuki_chrome_ui_library_query(&ui)[0]);
    assert(library->count>=1 && library->row[0].state==CIUKI_DL_RUNNING && library->row[0].bytes==5 && library->row[0].total==1024);
    assert(!strcmp(library->row[0].title,"safe.txt") && library->row[0].key==0);
    assert(ciuki_chrome_ui_library_row(&ui)==0 && !ui.dialog.items[10].disabled && !strcmp(ui.dialog.items[10].text,"&Cancel download"));
    assert(ui.dialog.items[8].disabled);              /* Open needs a saved file */
    assert(ciuki_download_table.data(d,data,5)==NSERROR_OK);downloads_changed(true);
    assert(library->row[0].bytes==10 && !strcmp(ui.dialog.items[7].items[0].text[1],"Downloading 0%"));
    unsigned finished=download_log.count;
    download_key(DU_KEY_DOWN); /* Search -> selected row; Delete cancels it */
    assert(ciuki_chrome_ui_library_focus(&ui)==LIB_LIST);
    download_key(DU_KEY_DELETE);
    assert(aborted==1 && destroyed==2 && !downloads[0]);
    assert(download_log.count==finished+1 && download_log.row[0].state==CIUKI_DL_CANCELLED && !strcmp(download_log.row[0].title,"safe.txt"));
    assert(library && library->count>=1 && library->row[0].state==CIUKI_DL_CANCELLED);     /* the row left the live part, kept as Cancelled */
    library_close();assert(!library && !ui.dialog.kind);
    chord_text_checks();
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.done(d);drain_workers();downloads_poll();
    download_key(DU_KEY_ESC);assert(destroyed==3 && !downloads[0]);
    d=ciuki_download_table.create(fake,NULL);assert(d);ciuki_download_table.error(d,"Disconnected");
    assert(destroyed==4 && !downloads[0]);
    assert(!setenv("CIUKI_DOWNLOAD_QUOTA_BYTES","4",1));
    d=ciuki_download_table.create(fake,NULL);assert(d);assert(ciuki_download_table.data(d,data,5)==NSERROR_SAVE_FAILED);
    downloads_poll();assert(destroyed==5 && aborted==2 && !downloads[0]);unsetenv("CIUKI_DOWNLOAD_QUOTA_BYTES");
    d=ciuki_download_table.create(fake,NULL);assert(d);assert(!ciuki_download_table.data(d,data,5));
    ciuki_download_table.done(d);drain_workers();submit_download(NULL);drain_workers();
    assert(!downloads[0] && ui.dialog.id==SAVED_DOWNLOAD);
    char saved[600];snprintf(saved,sizeof(saved),"%s/safe.txt",download_directory());
    assert(!unlink(saved));du_dialog_finish(&ui,2,NULL);
    d=ciuki_download_table.create(fake,NULL);assert(d);assert(!ciuki_download_table.data(d,data,5));
    ciuki_download_table.done(d);drain_workers();
    char drive_path[600];snprintf(drive_path,sizeof(drive_path),"C:%s/drive.txt",download_directory());
    for(char *p=drive_path;*p;p++)if(*p=='/')*p='\\';
    submit_download(drive_path);drain_workers();assert(!downloads[0] && ui.dialog.id==SAVED_DOWNLOAD);
    snprintf(saved,sizeof(saved),"%s/drive.txt",download_directory());
    char contents[5];FILE *file=fopen(saved,"rb");assert(file && fread(contents,1,5,file)==5 && !fclose(file));
    assert(!memcmp(contents,data,5) && !unlink(saved));du_dialog_finish(&ui,2,NULL);
    char native[560];
    assert(!file_dialog_path("d:\\Folder\\file.txt",native,sizeof(native)) && !strcmp(native,"/mnt/d/Folder/file.txt"));
    assert(!file_dialog_path("A:/file.txt",native,sizeof(native)) && !strcmp(native,"/mnt/a/file.txt"));
    assert(!file_dialog_path("z:/file.txt",native,sizeof(native)) && !strcmp(native,"/mnt/z/file.txt"));
    assert(file_dialog_path("C:relative.txt",native,sizeof(native)) && errno==EINVAL);
    assert(file_dialog_path("D:/file.txt",native,4) && errno==ENAMETOOLONG);
    puts("PASS real file-dialog default name, proxy username/cancel and Open payload after dialog close");
    puts("PASS drive-spelled Save with content readback; native C:/D:/A:/Z: paths, invalid and overflowing paths");
    slow_save_checks();shutdown_checks();
}
void *__real_realloc(void *,size_t);
/* The download stream's buffers grow on the UI thread (fetch callbacks).
 * fx-area-browser round 1's off-thread script compiler serialises bytecode
 * with QuickJS's dynamic buffers on its own thread (js_bytecode.inc
 * bc_worker, 138-311 KB here); those are not the stream's. */
void *__wrap_realloc(void *p,size_t bytes)
{ if(seen && bytes>largest && pthread_equal(pthread_self(),ui_thread))largest=bytes;return __real_realloc(p,bytes); }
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
    if(media_rejected)why="native free-space query rejected the drive index";
    else if(!checked && !seen && test_reported)why="a document replaced the attachment before any download callback";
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
    if(initialised && !checked && !strncmp(mode,"document-",9) && test_reported) {
        assert(!seen && !downloads[0]);checked=true;no_temporary();
        printf("PASS renderable disposition %s does not create a download\n",mode);
    }
    if(!checked && strcmp(mode,"callbacks"))fail_fast();
    if(initialised && !checked) {
        if(!strcmp(mode,"callbacks")) { callback_checks();no_temporary();checked=true;puts("PASS production callback table, Save retry/duplicate, progress and completed Cancel, disconnect, quota failure and temporary cleanup"); }
        downloads_poll();
        if(!checked && !strcmp(mode,"cancel") && downloads[0] && downloads[0]->context) {
            assert(!progress_download && !ui.dialog.kind);
            download_chord(DU_KEY_LCTRL,0x24);assert(library && library->count>=1 && ciuki_download_live(library->row[0].state));
            /* fx-dlcancel: acceptance waits 0.6 s after Ctrl+J, so the rows have been refreshed from the Search
             * field (four times a second while data arrives) before Down and Delete reach them */
            downloads_changed(true);
            assert(!ciuki_chrome_ui_library_query(&ui)[0] && library->count>=1 && ciuki_download_live(library->row[0].state));
            download_key(DU_KEY_DOWN);assert(ciuki_chrome_ui_library_focus(&ui)==LIB_LIST);
            download_key(DU_KEY_DELETE);library_close();checked=true;
        } else if(!checked && saving_download && ui.dialog.id==SAVE_DOWNLOAD) {
            assert(ui.dialog.kind==DU_DLG_SAVE && saving_download->store.complete);
            if(!strncmp(mode,"fixture-small",13)) {
                assert(!strcmp(saving_download->store.name,"beta-small.txt"));
                assert(saving_download->total==1024);
            }
            if(!strcmp(mode,"cancel-save") || !strcmp(mode,"empty-cancel") || !strcmp(mode,"empty-chunked-cancel")) {
                download_key(DU_KEY_ESC);checked=true;
            } else {
                char path[560];snprintf(path,sizeof(path),"%s/result.txt",download_directory());
                if(!strcmp(mode,"duplicate") && !retry) {
                    FILE *out=fopen(path,"wb");assert(out);assert(fwrite("old",1,3,out)==3 && !fclose(out));
                    submit_download(path);drain_workers();assert(downloads[0] && downloads[0]->store.complete);
                    assert(strstr(du_get(&ui,STATUS)->text,"already exists"));
                    assert(!unlink(path));retry++;
                } else if(!strcmp(mode,"denied") && !retry) {
                    /* A real permission refusal (EACCES), not a missing path. */
                    char sealed[600];snprintf(sealed,sizeof(sealed),"%s/sealed",download_directory());
                    assert(!mkdir(sealed,0555) || errno==EEXIST);
                    char target[640];snprintf(target,sizeof(target),"%s/result.txt",sealed);
                    submit_download(target);drain_workers();
                    assert(strstr(du_get(&ui,STATUS)->text,"Unable to save"));
                    assert(downloads[0] && downloads[0]->store.complete && ui.dialog.id==SAVE_DOWNLOAD);
                    assert(access(target,F_OK) && errno==ENOENT && !rmdir(sealed));retry++;
                } else {
                    submit_download(path);drain_workers();assert(ui.dialog.id==SAVED_DOWNLOAD && !downloads[0]);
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
