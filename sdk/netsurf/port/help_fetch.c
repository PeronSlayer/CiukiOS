/* SPDX-License-Identifier: GPL-2.0-only
 * NetSurf fetcher for Wine ITSS resources. The parent HHCTRL owns the CHM
 * storage and MIME binding. The renderer receives immutable body surfaces,
 * feeds the real HTML/CSS/image handlers and closes every transferred fd. */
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
static bool acceptable(const nsurl *url) { return url && ciuki_help_store>=0; }
static void *setup(struct fetch *parent,nsurl *url,bool only_2xx,bool downgrade,
                  const char *post,const struct fetch_multipart_data *multipart,const char **headers)
{
    struct help_fetch *f;
    (void)only_2xx;(void)downgrade;(void)headers;
    if (post || multipart || strlen(nsurl_access(url))>=CIUKI_HELP_URL_MAX) return NULL;
    f=calloc(1,sizeof(*f));if (!f) return NULL;
    f->url=strdup(nsurl_access(url));if (!f->url) { free(f);return NULL; }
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
        fetch_send_callback(&message,f->parent);f->phase=3;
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
    const char *names[]={"its","ms-its","mk"};
    if (ciuki_help_store<0) return NSERROR_OK;
    for (unsigned i=0;i<3;i++) {
        lwc_string *scheme;
        nserror error;
        if (lwc_intern_string(names[i],strlen(names[i]),&scheme)!=lwc_error_ok) return NSERROR_NOMEM;
        error=fetcher_add(scheme,&operations);if(error!=NSERROR_OK) { lwc_string_unref(scheme);return error; }
    }
    return NSERROR_OK;
}
