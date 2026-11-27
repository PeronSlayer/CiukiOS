/* SPDX-License-Identifier: GPL-2.0-only
 * NetSurf fetcher for Wine ITSS resources. The parent HHCTRL owns the CHM
 * storage and MIME binding. The renderer receives immutable body surfaces,
 * feeds the real HTML/CSS/image handlers and closes every transferred fd.
 * fx-mail round 2: with --mail-view the same store protocol serves the
 * Mail and News message view: mid: (the message's HTML) and cid: (its parts,
 * RFC 2392) instead of the CHM schemes, never cached (each message brings its
 * own parts), and the reports of refused resources and followed links.
 * fx-mail round 3: thismessage: (RFC 2557 section 5, the base of relative
 * references in a message without an absolute one) is fetched from the host
 * as well, and so are the http(s) URIs the host lists (CIUKI_HELP_PARTS: the
 * Content-Locations of the message's parts, RFC 2557 section 8.2): in the
 * mail view the http and https schemes go through a dispatcher that sends a
 * listed URI to the host and any other one to the network fetcher, which
 * still refuses it until the blocked content is shown.
 * fx-mail round 4 (lead decision D12): the message is shown at its thismessage:
 * URI; CIUKI_HELP_BASE gives the base its relative references resolve against
 * (ciuki_mail_base, read by NetSurf's HTML handler through patch 0069), and a
 * fragment of that base stays in the document. The base grants no fetch. */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <ciuki/channel.h>
#include <ciuki/surface.h>
#ifdef CIUKI_HOST
#include <sys/stat.h>
#endif
#include <libwapcaplet/libwapcaplet.h>
#include "utils/nsurl.h"
#include "content/fetch.h"
#include "content/fetchers.h"
#include "help_embed.h"
#include "chrome.h"
#include "utils/file.h"
#include "l10n.h"
#include "sdk/win32/help/help_bridge.h"
extern int ciuki_help_store;
struct help_fetch {
    struct help_fetch *next;
    struct fetch *parent;
    char *url;
    uint32_t token;
    size_t sent,bytes,offset,mapped;
    void *body;
    char mime[96];
    unsigned phase;
    bool active,aborted;
    const char *error;
};
static struct help_fetch *jobs,*current;
static uint32_t next_token;
static bool polling;
bool ciuki_mail_view,ciuki_mail_remote;
/* fx-mail round 2: URLs refused since the last NAVIGATE (a few kept to tell a
 * followed link from an image), whether that was reported, and a counter for
 * the OPEN/BLOCKED message tokens. */
static char *blocked[8];
static unsigned blocked_count;
static bool blocked_overflow,blocked_reported;
static uint32_t notice_token;
/* fx-mail round 3: the current message's part URIs, as the host sent them and parsed by NetSurf. */
static char *part_text[CIUKI_HELP_PARTS_MAX];
static nsurl *part_url[CIUKI_HELP_PARTS_MAX];
static unsigned part_count;
static struct { uint32_t token,expected; size_t used; char text[CIUKI_HELP_URL_MAX]; } part_in,base_in;
/* fx-mail round 4 (D12): the document Mail shows (a thismessage: URI) and the
 * base of its relative references (CIUKI_HELP_BASE, the HTML part's
 * Content-Location); the base never becomes the document's address. */
static nsurl *mail_document,*mail_base;
static void parts_clear(void)
{
    for(unsigned i=0;i<part_count;i++) { free(part_text[i]);nsurl_unref(part_url[i]); }
    part_count=0;
    if(mail_base) { nsurl_unref(mail_base);mail_base=NULL; }
    if(mail_document) { nsurl_unref(mail_document);mail_document=NULL; }
}
/* "<document URI> <base>": the document a BASE belongs to (Mail's thismessage:
 * URI, which holds no space) and the base itself; anything else clears both.
 * text is the reassembly buffer, split in place. */
static void base_set(char *text)
{
    char *space=strchr(text,' ');
    nsurl *doc=NULL,*base=NULL;
    if(mail_base) { nsurl_unref(mail_base);mail_base=NULL; }
    if(mail_document) { nsurl_unref(mail_document);mail_document=NULL; }
    if(!space || space==text || !space[1])return;
    *space=0;
    if(nsurl_create(text,&doc)!=NSERROR_OK)return;
    if(nsurl_create(space+1,&base)!=NSERROR_OK) { nsurl_unref(doc);return; }
    mail_document=doc;mail_base=base;
}
/* Patches 0069 (html.c, browser_window.c): the base of the HTML content at
 * `document` (a new reference) when it is the mail view's document and the
 * message gave one, else NULL (NetSurf's own base: the document's URL). */
nsurl *ciuki_mail_base(nsurl *document)
{
    if(!ciuki_mail_view || !mail_base || !mail_document || !document || !nsurl_compare(document,mail_document,NSURL_COMPLETE))return NULL;
    return nsurl_ref(mail_base);
}
static void parts_add(const char *text)
{
    nsurl *url=NULL;
    if(!text[0]) { parts_clear();return; }
    if(part_count==CIUKI_HELP_PARTS_MAX || nsurl_create(text,&url)!=NSERROR_OK)return;
    if(!(part_text[part_count]=strdup(text))) { nsurl_unref(url);return; }
    part_url[part_count++]=url;
}
/* The host's text for a listed URI (the Content-Location it resolved), else NULL. */
static const char *part_listed(const nsurl *url)
{
    for(unsigned i=0;i<part_count;i++)if(nsurl_compare((nsurl *)url,part_url[i],NSURL_COMPLETE))return part_text[i];
    return NULL;
}
static void send_text(unsigned op,const char *text)
{
    size_t total=strlen(text)+1;
    if(total>CIUKI_HELP_URL_MAX || ciuki_help_store<0)return;
    if(!++notice_token)++notice_token;
    for(size_t offset=0;offset<total;) {
        struct ciuki_message m;
        size_t n=total-offset;if(n>236)n=236;
        ciuki_help_message(&m,op,notice_token|0x80000000u);
        ciuki_wh_put32(m.data+12,total);ciuki_wh_put32(m.data+16,offset);
        memcpy(m.data+20,text+offset,n);m.length+=n;
        if(ciuki_channel_send(ciuki_help_store,&m,1))return;      /* a full channel drops the notice, never the view */
        offset+=n;
    }
}
void ciuki_mail_reset(void)
{
    for(unsigned i=0;i<blocked_count;i++)free(blocked[i]);
    blocked_count=0;blocked_overflow=blocked_reported=false;ciuki_mail_remote=false;
}
void ciuki_mail_note_blocked(const struct nsurl *url)
{
    const char *text=nsurl_access(url);
    if(!ciuki_mail_view)return;
    for(unsigned i=0;i<blocked_count;i++)if(!strcmp(blocked[i],text))return;
    if(blocked_count==sizeof(blocked)/sizeof(blocked[0]) || !(blocked[blocked_count]=strdup(text))) { blocked_overflow=true;return; }
    blocked_count++;
}
void ciuki_mail_flush(void)
{
    if(!ciuki_mail_view || blocked_reported || (!blocked_count && !blocked_overflow))return;
    blocked_reported=true;
    send_text(CIUKI_HELP_BLOCKED,blocked_count?blocked[0]:"");
}
/* Patch 0069: NetSurf's file: fetcher asks before reading. The mail view
 * reads only the browser's own resources (resource: redirects to file: URLs
 * below ciuki_resource_path); anything else a message names is refused. */
extern const char *ciuki_resource_path;
bool ciuki_file_acceptable(const nsurl *url)
{
    char *path=NULL;size_t n;bool inside;
    if(!ciuki_mail_view)return true;
    if(netsurf_nsurl_to_path((struct nsurl *)url,&path)!=NSERROR_OK || !path) { ciuki_mail_note_blocked(url);return false; }
    n=strlen(ciuki_resource_path);while(n && ciuki_resource_path[n-1]=='/')n--;
    inside=n && !strncmp(path,ciuki_resource_path,n) && path[n]=='/' && !strstr(path,"/../") && !strstr(path,"/./");
    free(path);
    if(!inside)ciuki_mail_note_blocked(url);
    return inside;
}
nserror ciuki_launch_url(struct nsurl *url)
{
    const char *text=nsurl_access(url);
    if(!ciuki_mail_view)return NSERROR_NO_FETCH_HANDLER;
    for(unsigned i=0;i<blocked_count;i++)if(!strcmp(blocked[i],text)) {  /* a followed link, not blocked content */
        free(blocked[i]);blocked[i]=blocked[--blocked_count];break;
    }
    send_text(CIUKI_HELP_OPEN,text);
    return NSERROR_OK;
}
static int body_info(int fd,struct ciuki_surface_info *info)
{
#ifdef CIUKI_HOST
    struct stat stat;
    if(fstat(fd,&stat) || stat.st_size<=0 || (uint64_t)stat.st_size>CIUKI_HELP_BODY_MAX)return -1;
    info->allocation_bytes=stat.st_size;return 0;
#else
    return ciuki_surface_info(fd,info);
#endif
}
static void *body_map(int fd,size_t bytes)
{
#ifdef CIUKI_HOST
    return mmap(NULL,bytes,PROT_READ,MAP_SHARED,fd,0);
#else
    (void)bytes;return ciuki_surface_map(fd,PROT_READ);
#endif
}
static bool initialise(lwc_string *scheme) { (void)scheme;return ciuki_help_store>=0; }
static void drain(void);
static bool acceptable(const nsurl *url)
{
    if(ciuki_mail_view)drain();                      /* round 3: the PARTS list precedes the NAVIGATE */
    return url && ciuki_help_store>=0;
}
static void *setup(struct fetch *parent,nsurl *url,bool only_2xx,bool downgrade,
                  const char *post,const struct fetch_multipart_data *multipart,const char **headers)
{
    struct help_fetch *f;
    (void)only_2xx;(void)downgrade;(void)headers;
    const char *text=ciuki_mail_view && part_listed(url)?part_listed(url):nsurl_access(url);   /* round 3: the host's own spelling */
    if (post || multipart || strlen(text)>=CIUKI_HELP_URL_MAX) return NULL;
    f=calloc(1,sizeof(*f));if (!f) return NULL;
    f->url=strdup(text);if (!f->url) { free(f);return NULL; }
    f->parent=parent;f->token=++next_token;if (!f->token) f->token=++next_token;
    f->next=jobs;jobs=f;return f;
}
static bool start(void *context) { ((struct help_fetch *)context)->active=true;return true; }
static void free_context(void *context)
{
    struct help_fetch *f=context,**p=&jobs;
    while (*p && *p!=f) p=&(*p)->next;
    if (*p) *p=f->next;
    if (current==f) current=NULL;
    if (f->body) munmap(f->body,f->mapped);
    free(f->url);free(f);
}
static void abort_fetch(void *context)
{
    struct help_fetch *f=context;f->aborted=true;
    if (!polling) { fetch_remove_from_queues(f->parent);fetch_free(f->parent); }
}
static void finish(struct help_fetch *f)
{ fetch_remove_from_queues(f->parent);fetch_free(f->parent); }
static void receive_body(void)
{
    struct ciuki_message m;
    int got;
    while ((got=ciuki_channel_recv(ciuki_help_store,&m,1))==1) {
        struct help_fetch *f=current;
        if (ciuki_mail_view && ciuki_help_valid(&m) && ciuki_wh_u32(m.data+4)==CIUKI_HELP_PARTS) {   /* round 3 */
            int done=ciuki_help_fragment(&m,CIUKI_HELP_PARTS,&part_in.token,&part_in.expected,&part_in.used,part_in.text);
            if (done==1) parts_add(part_in.text);
            for (unsigned i=0;i<m.fd_count && i<CIUKI_MESSAGE_FD_MAX;i++) close(m.fds[i]);
            continue;
        }
        if (ciuki_mail_view && ciuki_help_valid(&m) && ciuki_wh_u32(m.data+4)==CIUKI_HELP_BASE) {    /* round 4 (D12) */
            int done=ciuki_help_fragment(&m,CIUKI_HELP_BASE,&base_in.token,&base_in.expected,&base_in.used,base_in.text);
            if (done==1) base_set(base_in.text);
            for (unsigned i=0;i<m.fd_count && i<CIUKI_MESSAGE_FD_MAX;i++) close(m.fds[i]);
            continue;
        }
        bool valid=ciuki_help_valid(&m) && ciuki_wh_u32(m.data+4)==CIUKI_HELP_BODY && m.length>=29 &&
            f && f->phase==1 && ciuki_wh_u32(m.data+8)==f->token;
        if (valid) {
            uint32_t status=ciuki_wh_u32(m.data+20),bytes=ciuki_wh_u32(m.data+24);
            size_t length=m.length-28;
            if (!status && bytes<=CIUKI_HELP_BODY_MAX && length<=sizeof(f->mime) &&
                memchr(m.data+28,0,length) && !memchr(m.data+28,'\r',length) && !memchr(m.data+28,'\n',length) &&
                m.fd_count==(bytes?1u:0u)) {
                struct ciuki_surface_info info={.size=sizeof(info)};
                if (!bytes || (!body_info(m.fds[0],&info) && bytes<=info.allocation_bytes)) {
                    void *map=bytes?body_map(m.fds[0],info.allocation_bytes):NULL;
                    if (!bytes || (map && map!=MAP_FAILED)) {
                        f->body=map;f->bytes=bytes;f->mapped=info.allocation_bytes;
                        memcpy(f->mime,m.data+28,length);f->phase=2;
                    } else f->error=_("Unable to map HTML Help content");
                } else f->error=_("Invalid HTML Help content surface");
            } else f->error=_("HTML Help content was not found");
        }
        for (unsigned i=0;i<m.fd_count && i<CIUKI_MESSAGE_FD_MAX;i++) close(m.fds[i]);
    }
    if (!got || (got<0 && errno!=EAGAIN && errno!=EINTR)) {
        for (struct help_fetch *f=jobs;f;f=f->next) f->error=_("HTML Help storage connection closed");
    }
}
static void poll_fetch(lwc_string *scheme)
{
    struct help_fetch *f;
    fetch_msg message;
    (void)scheme;
    if (polling) return;
    polling=true;
    receive_body();
    if (!current) for (f=jobs;f;f=f->next) if (f->active) { current=f;break; }
    f=current;
    if (!f) goto done;
    if (f->aborted) { finish(f);goto done; }
    if (f->error) {
        message=(fetch_msg){.type=FETCH_ERROR,.data.error=f->error};
        fetch_send_callback(&message,f->parent);finish(f);goto done;
    }
    if (!f->phase) {
        size_t total=strlen(f->url)+1;
        while (f->sent<total) {
            struct ciuki_message request;
            size_t n=total-f->sent;if(n>236)n=236;
            ciuki_help_message(&request,CIUKI_HELP_FETCH,f->token);
            ciuki_wh_put32(request.data+12,total);ciuki_wh_put32(request.data+16,f->sent);
            memcpy(request.data+20,f->url+f->sent,n);request.length+=n;
            if (ciuki_channel_send(ciuki_help_store,&request,1)) {
                if (errno!=EAGAIN && errno!=EINTR) f->error=_("Unable to request HTML Help content");
                goto done;
            }
            f->sent+=n;
        }
        f->phase=1;
    } else if (f->phase==2) {
        char header[160];
        int count=snprintf(header,sizeof(header),"Content-Type: %s",f->mime);   /* l10n-ignore: HTTP header */
        fetch_set_http_code(f->parent,200);
        message=(fetch_msg){.type=FETCH_HEADER};message.data.header_or_data.buf=(const uint8_t *)header;message.data.header_or_data.len=count;
        fetch_send_callback(&message,f->parent);
        if(ciuki_mail_view && !f->aborted) {                     /* RFC 9111 5.2.2.5: another message may reuse a Content-ID */
            static const char no_store[]="Cache-Control: no-store";   /* l10n-ignore: HTTP header */
            message=(fetch_msg){.type=FETCH_HEADER};message.data.header_or_data.buf=(const uint8_t *)no_store;message.data.header_or_data.len=sizeof(no_store)-1;
            fetch_send_callback(&message,f->parent);
        }
        f->phase=3;
    } else if (f->phase==3) {
        if (f->offset<f->bytes) {
            size_t n=f->bytes-f->offset;if(n>16384)n=16384;
            message=(fetch_msg){.type=FETCH_DATA};message.data.header_or_data.buf=(const uint8_t *)f->body+f->offset;message.data.header_or_data.len=n;
            f->offset+=n;fetch_send_callback(&message,f->parent);
        } else {
            message=(fetch_msg){.type=FETCH_FINISHED};fetch_send_callback(&message,f->parent);finish(f);
        }
    }
done:
    polling=false;
}
static int fdset(lwc_string *scheme,fd_set *read,fd_set *write,fd_set *error)
{
    (void)scheme;
    if (ciuki_help_store<0 || ciuki_help_store>=FD_SETSIZE) return -1;
    FD_SET(ciuki_help_store,read);FD_SET(ciuki_help_store,error);
    if (current && !current->phase) FD_SET(ciuki_help_store,write);
    return ciuki_help_store;
}
static void finalise(lwc_string *scheme) { (void)scheme; }
int ciuki_help_fetch_register(void)
{
    static const struct fetcher_operation_table operations={initialise,acceptable,setup,start,abort_fetch,free_context,poll_fetch,fdset,finalise};
    const char *help_names[]={"its","ms-its","mk"},*mail_names[]={"mid","cid","thismessage"};
    const char **names=ciuki_mail_view?mail_names:help_names;
    if (ciuki_help_store<0) return NSERROR_OK;
    for (unsigned i=0;i<3u;i++) {
        lwc_string *scheme;
        nserror error;
        if (lwc_intern_string(names[i],strlen(names[i]),&scheme)!=lwc_error_ok) return NSERROR_NOMEM;
        error=fetcher_add(scheme,&operations);if(error!=NSERROR_OK) { lwc_string_unref(scheme);return error; }
    }
    return NSERROR_OK;
}

/* ---- fx-mail round 3: http and https in the mail view ---- */
static const struct fetcher_operation_table *network;
struct mail_job { bool local; void *inner; };
static void drain(void)
{
    if(polling || ciuki_help_store<0)return;
    polling=true;receive_body();polling=false;
}
static bool mail_initialise(lwc_string *scheme) { return network->initialise(scheme); }
static bool mail_acceptable(const nsurl *url)
{
    drain();                                         /* PARTS precede the NAVIGATE that fetches the document */
    if(part_listed(url))return ciuki_help_store>=0;
    return network->acceptable(url);
}
static void *mail_setup(struct fetch *parent,nsurl *url,bool only_2xx,bool downgrade,
                        const char *post,const struct fetch_multipart_data *multipart,const char **headers)
{
    struct mail_job *j=calloc(1,sizeof(*j));if(!j)return NULL;
    j->local=part_listed(url)!=NULL;
    j->inner=j->local?setup(parent,url,only_2xx,downgrade,post,multipart,headers):network->setup(parent,url,only_2xx,downgrade,post,multipart,headers);
    if(!j->inner) { free(j);return NULL; }
    return j;
}
static bool mail_start(void *c) { struct mail_job *j=c;return j->local?start(j->inner):network->start(j->inner); }
static void mail_abort(void *c) { struct mail_job *j=c;if(j->local)abort_fetch(j->inner);else network->abort(j->inner); }
static void mail_free(void *c) { struct mail_job *j=c;if(j->local)free_context(j->inner);else network->free(j->inner);free(j); }
static void mail_poll(lwc_string *scheme) { network->poll(scheme);poll_fetch(scheme); }
static int mail_fdset(lwc_string *scheme,fd_set *read,fd_set *write,fd_set *error)
{
    int a=network->fdset?network->fdset(scheme,read,write,error):-1,b=fdset(scheme,read,write,error);
    return a>b?a:b;
}
static void mail_finalise(lwc_string *scheme) { network->finalise(scheme);parts_clear(); }
const struct fetcher_operation_table *ciuki_mail_fetcher(const struct fetcher_operation_table *http)
{
    static const struct fetcher_operation_table dispatch={mail_initialise,mail_acceptable,mail_setup,mail_start,mail_abort,mail_free,mail_poll,mail_fdset,mail_finalise};
    if(!ciuki_mail_view || ciuki_help_store<0)return http;
    network=http;return &dispatch;
}
