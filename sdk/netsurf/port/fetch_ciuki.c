#include "apps/control/internet_storage.h"
#include "frontends/framebuffer/ciuki/advisor.h"
#include "frontends/framebuffer/ciuki/proxy.h"
#include "frontends/framebuffer/ciuki/multipart.h"
#include "frontends/framebuffer/ciuki/pac.h"
#include "frontends/framebuffer/ciuki/offline_cache.h"
#include "l10n.h" /* fx-l10n: build.py copies it beside content/fetchers/ciuki.c */
/* NetSurf 3.11 fetcher binding. SPDX-License-Identifier: GPL-2.0-only */
#include <stdbool.h>
#include "apps/libdeskui/completion.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <libwapcaplet/libwapcaplet.h>
#include "utils/errors.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "utils/inet.h"
#include "netsurf/ssl_certs.h"
#include "content/fetch.h"
#include "content/fetchers.h"
#include "content/urldb.h"
#include "framebuffer/ciuki/net.h"
#include "framebuffer/ciuki/testmode.h"
#include "framebuffer/ciuki/help_embed.h"
extern const struct cp_internet_options *ciuki_chrome_internet(void);
struct pac_evaluation;
struct ciuki_fetch {
    struct ciuki_job *source;
    struct ciuki_pac_routes routes;unsigned route;
    struct pac_evaluation *evaluation;
    struct ciuki_offline_cache *cache;FILE *offline;
    bool routed,waiting,cached,cache_checked,private_request,force_network;
    struct ciuki_advisor advisor;
    struct ciuki_fetch *next;
    struct fetch *parent;
    nsurl *url;
    struct ciuki_job *job;
    bool active,aborted,only_2xx,download_stream;
    const char *error;
    fetch_msg_type terminal;
    size_t delivered; /* decoded body bytes handed to the core (f6-18 observer) */
    char realm[256];  /* fx-bc-nw5: FETCH_AUTH protection space */
    bool logon;       /* the security zone lets this site ask for a logon */
    bool omit;        /* fx-browser2-js: credentials mode omit: no cookies, no logon, Set-Cookie ignored */
};
/* Host harnesses link the fetcher without chrome.c: silent defaults. */
__attribute__((weak)) void ciuki_test_fetch_observe(const char *url,unsigned status,size_t bytes,int tls_error,const char *error)
{ (void)url;(void)status;(void)bytes;(void)tls_error;(void)error; }
__attribute__((weak)) const br_x509_trust_anchor *ciuki_test_anchors(size_t *count) { *count=0;return NULL; }
__attribute__((weak)) void ciuki_chrome_proxy_prompt(const char *host,unsigned port) { (void)host;(void)port; }
__attribute__((weak)) const char *ciuki_chrome_cache_profile(void) {return NULL;}
__attribute__((weak)) int ciuki_chrome_network_gate(void) {return 1;}
static void observe(struct ciuki_fetch *f)
{
    unsigned status=f->job && f->job->http ? f->job->http->status : 0;
    int tls=f->job && f->job->secure ? (int)f->job->tls_error : -1;
    ciuki_test_fetch_observe(f->url?nsurl_access(f->url):NULL,status,f->delivered,tls,f->error?f->error:f->job?f->job->error:NULL);
}
#ifdef CIUKI_HOST
/* Host harness equivalents of the native channel syscalls and the browser
 * wait hook (target: kernel syscalls and nsfb_surface.c). A channel pair is a
 * socketpair; only the one-byte wake tokens of completion.h cross it. */
#include <sys/socket.h>
__attribute__((weak)) int (*ciuki_browser_wait)(int,int);
__attribute__((weak)) int ciuki_channel_pair(int *fds)
{ int s[2];int type=((&ciuki_help_store && ciuki_help_store>=0) || ciuki_browser_embedded())?SOCK_SEQPACKET:SOCK_STREAM;
  if(socketpair(AF_UNIX,type,0,s))return -1;fds[0]=s[0];fds[1]=s[1];return 0; }
__attribute__((weak)) int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    if((&ciuki_help_store && ciuki_help_store>=0) || ciuki_browser_embedded()) {
        struct iovec vector={(void *)m,sizeof(*m)};
        char control[CMSG_SPACE(4*sizeof(int))];
        struct msghdr header={.msg_iov=&vector,.msg_iovlen=1};
        if(m->fd_count>4){errno=EINVAL;return -1;}
        if(m->fd_count) {
            struct cmsghdr *c;
            memset(control,0,sizeof(control));header.msg_control=control;header.msg_controllen=CMSG_SPACE(m->fd_count*sizeof(int));
            c=CMSG_FIRSTHDR(&header);c->cmsg_level=SOL_SOCKET;c->cmsg_type=SCM_RIGHTS;c->cmsg_len=CMSG_LEN(m->fd_count*sizeof(int));
            memcpy(CMSG_DATA(c),m->fds,m->fd_count*sizeof(int));
        }
        return sendmsg(fd,&header,MSG_NOSIGNAL|((flags&DONTWAIT)?MSG_DONTWAIT:0))==(ssize_t)sizeof(*m)?0:-1;
    }
    (void)m;ssize_t n=send(fd,"x",1,MSG_NOSIGNAL|((flags&DONTWAIT)?MSG_DONTWAIT:0));
    return n==1?0:-1;
}
__attribute__((weak)) int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    if((&ciuki_help_store && ciuki_help_store>=0) || ciuki_browser_embedded()) {
        struct iovec vector={m,sizeof(*m)};
        char control[CMSG_SPACE(4*sizeof(int))];
        struct msghdr header={.msg_iov=&vector,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof(control)};
        int received[4],count=0;
        ssize_t n=recvmsg(fd,&header,(flags&DONTWAIT)?MSG_DONTWAIT:0);
        if(n<=0)return n==0?0:-1;
        for(struct cmsghdr *c=CMSG_FIRSTHDR(&header);c;c=CMSG_NXTHDR(&header,c)) {
            if(c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_RIGHTS && c->cmsg_len>=CMSG_LEN(0)) {
                size_t bytes=c->cmsg_len-CMSG_LEN(0);
                for(size_t i=0;i+sizeof(int)<=bytes;i+=sizeof(int)) {
                    int value;memcpy(&value,(char *)CMSG_DATA(c)+i,sizeof(value));
                    if(count<4)received[count++]=value;else close(value);
                }
            }
        }
        if(n!=sizeof(*m) || (header.msg_flags&(MSG_TRUNC|MSG_CTRUNC)) || m->fd_count!=(unsigned)count) {
            for(int i=0;i<count;i++)close(received[i]);errno=EPROTO;return -1;
        }
        for(int i=0;i<count;i++)m->fds[i]=received[i];
        return 1;
    }
    char c;ssize_t n=recv(fd,&c,1,(flags&DONTWAIT)?MSG_DONTWAIT:0);
    if(n==1){memset(m,0,sizeof(*m));m->length=1;m->data[0]=(unsigned char)c;return 1;}
    return n==0?0:-1;
}
#endif
static struct ciuki_net *network;
static struct du_completion completion;
static int completion_live;
static struct ciuki_fetch *jobs;
static unsigned references;
static bool in_poll;
/* Called by llcache for initially streamed fetches and later promotion.
 * Keep document fetches at their original encoded and decoded admission. */
void ciuki_fetch_download_stream(struct fetch *parent)
{
    for(struct ciuki_fetch *f=jobs;f;f=f->next)if(f->parent==parent) {
        f->download_stream=true;
        if(f->job && f->job->http)f->job->http->body_limit=CIUKI_HTTP_DOWNLOAD;
    }
}

static unsigned cookie_count;
static const struct cookie_data *oldest_cookie;
static char cookie_keys[3][CIUKI_HTTP_LINE+1];
static bool count_cookie(const struct cookie_data *cookie)
{
    cookie_count++;
    if(!oldest_cookie || cookie->last_used<oldest_cookie->last_used)oldest_cookie=cookie;
    return cookie_count<=200;
}
static bool trim_cookies(void)
{
    /* Retention is enforced in NetSurf's database, including session cookies.
     * Delete outside the iterator and retain no cookie pointers afterwards. */
    for(;;){
        cookie_count=0;oldest_cookie=NULL;urldb_iterate_cookies(count_cookie);
        if(cookie_count<=200)break;
        const char *keys[]={oldest_cookie->domain,oldest_cookie->path,oldest_cookie->name};
        for(unsigned i=0;i<3;i++){
            size_t n=strnlen(keys[i],CIUKI_HTTP_LINE+1);if(n>CIUKI_HTTP_LINE){oldest_cookie=NULL;return false;}
            memcpy(cookie_keys[i],keys[i],n+1);
        }
        /* delete_cookie continues traversing other hosts after releasing the
         * cookie; its arguments must outlive that traversal. */
        urldb_delete_cookie(cookie_keys[0],cookie_keys[1],cookie_keys[2]);
    }
    oldest_cookie=NULL;
    return true;
}
static bool notify(struct ciuki_fetch *f,const fetch_msg *msg)
{ if(f->aborted)return false;fetch_send_callback(msg,f->parent);return !f->aborted; }
static bool http_event(void *context,enum ciuki_http_event e,const void *bytes,size_t count)
{
    struct ciuki_fetch *f=context;
    if(f->aborted)return false;
    struct ciuki_http *p=f->job->http;
    if(f->cache) {
        if(e==CIUKI_HTTP_HEADER)ciuki_offline_header(f->cache,bytes,count);
        else if(e==CIUKI_HTTP_HEAD)ciuki_offline_data(f->cache,"\r\n",2);
        else if(e==CIUKI_HTTP_DATA)ciuki_offline_data(f->cache,bytes,count);
    }
    fetch_set_http_code(f->parent,p->status);
    if(e==CIUKI_HTTP_HEADER && !ciuki_advisor_header(&f->advisor,bytes,count,nsurl_access(f->url))) {
        ciuki_net_failure(f->job,_("Content Advisor refused this page's rating."));f->error=f->job->error;return false;
    }
    if(e==CIUKI_HTTP_HEAD){
        /* Also restore admission after an idempotent pooled-socket retry. */
        if(f->download_stream)p->body_limit=CIUKI_HTTP_DOWNLOAD;
        struct ciuki_tls *tls=ciuki_net_tls(f->job);
        if(tls){
            const unsigned char *der;const struct ciuki_tls_cert *certs;
            struct cert_chain chain={0};chain.depth=ciuki_tls_certificates(tls,&der,&certs);
            for(size_t i=0;i<chain.depth;i++){
                chain.certs[i].der=(uint8_t *)der+certs[i].offset;
                chain.certs[i].der_length=certs[i].bytes;chain.certs[i].err=SSL_CERT_ERR_OK;
            }
            fetch_msg message={.type=FETCH_CERTS,.data.chain=&chain};
            if(!notify(f,&message))return false;
        }
        if(p->status==304 && !f->job->post){
            if(f->advisor.enabled) { ciuki_net_failure(f->job,_("Content Advisor requires a fresh rated response."));f->error=f->job->error; }
            else f->terminal=FETCH_NOTMODIFIED;return false;
        }
        if((p->status==301||p->status==302||p->status==303||p->status==307||p->status==308) && p->location[0]){
            nsurl *to=NULL;
            if(nsurl_join(f->url,p->location,&to)!=NSERROR_OK)f->error=_("Invalid HTTP redirect URL.");
            else{
                enum nsurl_scheme_type scheme=nsurl_get_scheme_type(to);
                if(scheme!=NSURL_SCHEME_HTTP && scheme!=NSURL_SCHEME_HTTPS)f->error=_("Unsupported HTTP redirect scheme.");
                else if(f->job->secure && scheme!=NSURL_SCHEME_HTTPS)f->error=_("HTTPS redirect to an insecure connection was refused.");
                else {f->terminal=FETCH_REDIRECT;ciuki_net_record(f->job,CIUKI_FETCH_REDIRECT);}
                nsurl_unref(to);
            }
            if(f->error){ciuki_net_failure(f->job,f->error);f->error=f->job->error;}
            return false;
        }
        if(p->status==401) {
            /* fx-bc-nw5: the job already answered with the stored
             * credentials (net.c); a final 401 asks the core to prompt, as
             * the upstream curl fetcher does (FETCH_AUTH with the realm). */
            const char *refused=!f->logon?_("Your security settings for this zone do not allow logging on to this site (Anonymous logon)."):
                !ciuki_net_auth_supported(f->job)?_("The server requires a logon method that is not supported (only Basic, Digest and NTLM are)."):NULL;
            if(refused) { ciuki_net_failure(f->job,refused);f->error=f->job->error;return false; }
            const char *realm=ciuki_net_auth_realm(f->job);
            snprintf(f->realm,sizeof(f->realm),"%s",realm?realm:f->job->host);
            f->terminal=FETCH_AUTH;return false;
        }
        if(p->status==407){ciuki_net_failure(f->job,_("Proxy authentication required. Enter credentials and retry."));f->error=f->job->error;return false;}
        if(f->only_2xx && (p->status<200 || p->status>299)){ciuki_net_failure(f->job,_("The server returned an unsuccessful HTTP status."));f->error=f->job->error;return false;}
        if(f->advisor.enabled && !f->advisor.html && !ciuki_advisor_finish(&f->advisor,nsurl_access(f->url))) {
            ciuki_net_failure(f->job,_("Content Advisor refused this unrated resource."));f->error=f->job->error;return false;
        }
        return true;
    }
    if(e==CIUKI_HTTP_HEADER && count>11 && !strncasecmp(bytes,"Set-Cookie:",11) && !f->omit){
        /* NetSurf owns domain/path/Secure/HttpOnly/PSL/context policy. */
        const char *s=bytes;size_t n=count-13;char *cookie=malloc(n+1);
        if(!cookie){ciuki_net_failure(f->job,_("Unable to allocate HTTP cookie."));f->error=f->job->error;return false;}
        memcpy(cookie,s+11,n);cookie[n]=0;
        extern const struct cp_internet_options *ciuki_chrome_internet(void);
        lwc_string *host=nsurl_get_component(f->url,NSURL_HOST);
        if(internet_allowed(ciuki_chrome_internet(),host?lwc_string_data(host):"",INTERNET_COOKIE))fetch_set_cookie(f->parent,cookie);
        if(host)lwc_string_unref(host);free(cookie);
        if(!trim_cookies()){ciuki_net_failure(f->job,_("Stored cookie exceeds the browser limit."));f->error=f->job->error;return false;}
        if(f->aborted)return false;
    }
    if(e==CIUKI_HTTP_DATA && f->advisor.enabled && f->advisor.html) {
        if(!ciuki_advisor_buffer(&f->advisor,bytes,count)) { ciuki_net_failure(f->job,_("Content Advisor could not inspect this page within the document limit."));f->error=f->job->error;return false; }
        return true;
    }
    fetch_msg msg={.type=e==CIUKI_HTTP_DATA?FETCH_DATA:FETCH_HEADER};
    msg.data.header_or_data.buf=bytes;msg.data.header_or_data.len=count;
    if(e==CIUKI_HTTP_DATA)f->delivered+=count;
    return notify(f,&msg);
}
static bool initialise(lwc_string *scheme)
{
    (void)scheme;
    if(!references){
        size_t count=0;const br_x509_trust_anchor *anchors=ciuki_test_anchors(&count);
        network=ciuki_net_create(anchors,count);if(!network)return false;
        if(completion_live)ciuki_net_notify(network,du_completion_notify,&completion);
    }
    references++;return true;
}
static bool acceptable(const nsurl *url)
{
    enum nsurl_scheme_type scheme=nsurl_get_scheme_type(url);
    /* fx-mail round 2: the mail view loads no remote resource (web beacons) until the
     * user shows the blocked content of the message, as Outlook Express 6 SP2. */
    if(ciuki_mail_view && !ciuki_mail_remote) { ciuki_mail_note_blocked(url);return false; }
    return (scheme==NSURL_SCHEME_HTTP||scheme==NSURL_SCHEME_HTTPS) && nsurl_has_component(url,NSURL_HOST);
}
#include "frontends/framebuffer/ciuki/fetch_policy.inc"
static void *setup(struct fetch *parent,nsurl *url,bool only_2xx,bool downgrade,const char *post,
    const struct fetch_multipart_data *multipart,const char **headers)
{
    (void)downgrade; /* Never authorises a weaker protocol or certificate check. */
    struct ciuki_fetch *f=calloc(1,sizeof(*f));if(!f)return NULL;
    f->parent=parent;f->url=nsurl_ref(url);f->only_2xx=only_2xx;f->terminal=FETCH_FINISHED;
    lwc_string *host=nsurl_get_component(url,NSURL_HOST),*port=nsurl_get_component(url,NSURL_PORT);
    char *target=NULL,*cookie=NULL,*form=NULL;size_t length=0;
    char form_type[101];
    struct ciuki_request r={.tls=nsurl_get_scheme_type(url)==NSURL_SCHEME_HTTPS,.post=post,.headers=headers};
    extern const struct cp_internet_options *ciuki_chrome_internet(void);
    const struct cp_internet_options *options=ciuki_chrome_internet();char proxy_auth[264];
    f->advisor=(struct ciuki_advisor){.enabled=options->advisor && !internet_site_match(options->approved,host ? lwc_string_data(host) : ""),.unrated=options->unrated,.html=1,.rating=-1};
    memcpy(f->advisor.limits,options->ratings,sizeof(f->advisor.limits));
    if(f->advisor.enabled)for(unsigned i=0;i<PICS_SERVICES;i++)if(options->rating_paths[i][0]) {
        if(!pics_service_path_valid(options->rating_paths[i]) || pics_custom_load(&f->advisor.custom[f->advisor.custom_count],options->rating_paths[i],options->rating_settings[i])) {
            f->error=_("An installed Content Advisor rating service is unavailable or changed.");break;
        }
        f->advisor.custom_count++;
    }
    /* fx-browser2-js: a script's fetch() (js_fetch.c) talks to this fetcher through the header list.  A POST names its
     * own Content-Type there (the request line builder writes the type itself); three private lines carry the
     * Fetch standard's request attributes the core fetch API has no field for: "X-Ciuki-Body-Length: N" (the body is N bytes,
     * not a URL-encoded string), "X-Ciuki-Credentials: omit" (credentials
     * mode omit, or a cross-origin request without credentials: no cookie, no stored logon, Set-Cookie ignored)
     * and "X-Ciuki-Method: OPTIONS" (a CORS preflight).  All three are taken out of the list here; js_fetch.c never lets a
     * page set them. */
    char script_type[101];const char *typed_headers[CIUKI_HTTP_FIELDS+1];
    size_t raw_length=0;
    if(headers) {
        unsigned used=0;bool typed=false,changed=false;
        for(unsigned i=0;headers[i];i++) {
            if(!strncasecmp(headers[i],"X-Ciuki-Credentials:",20)) { f->omit=true;changed=true;continue; }
            if(!strncasecmp(headers[i],"X-Ciuki-Body-Length:",20)) {
                /* a script's request body of exactly this many bytes (any value, NUL included) at `post` */
                char *end=NULL;unsigned long v=strtoul(headers[i]+20,&end,10);
                if(post && end && v>0 && v<=CIUKI_HTTP_POST)raw_length=(size_t)v;
                changed=true;continue;
            }
            if(!strncasecmp(headers[i],"X-Ciuki-Method:",15)) {
                const char *value=headers[i]+15;while(*value==' ' || *value=='\t')value++;
                if(!post && !strcmp(value,"OPTIONS"))r.options=true;
                changed=true;continue;
            }
            if(post && !strncasecmp(headers[i],"Content-Type:",13)) {
                const char *value=headers[i]+13;while(*value==' ' || *value=='\t')value++;
                if(strlen(value)<sizeof(script_type)) { memcpy(script_type,value,strlen(value)+1);typed=true; }
                changed=true;continue;
            }
            if(used==CIUKI_HTTP_FIELDS) { f->error=_("Too many HTTP request headers.");break; }
            typed_headers[used++]=headers[i];
        }
        typed_headers[used]=NULL;
        if(typed)r.post_type=script_type;
        if(raw_length)r.post_bytes=raw_length;
        if(changed) { r.headers=typed_headers;headers=typed_headers; }
    }
    const char *fresh_headers[CIUKI_HTTP_FIELDS+1];
    if(f->advisor.enabled) {
        unsigned used=0;
        if(headers)for(unsigned i=0;headers[i];i++) {
            if(i==CIUKI_HTTP_FIELDS) { f->error=_("Too many HTTP request headers.");break; }
            if(!strncasecmp(headers[i],"If-Modified-Since:",18) || !strncasecmp(headers[i],"If-None-Match:",14))continue;
            fresh_headers[used++]=headers[i];
        }
        fresh_headers[used]=NULL;r.headers=fresh_headers;
    }
    const char *proxy_target=host?lwc_string_data(host):"";
    if(nsoption_bool(http_proxy) && !(options->bypass_local && internet_zone(options,proxy_target)==1) &&
       !internet_proxy_exception(options,proxy_target)) {
        r.proxy_host=nsoption_charp(http_proxy_host);r.proxy_port=nsoption_int(http_proxy_port);
        /* fx-bc-nw5: LAN Settings > Advanced. Without "Use the same proxy
         * server for all protocols", HTTPS uses the Secure entry, and a
         * blank Secure entry connects directly (IE 5 behaviour). The stored
         * credentials belong to the main proxy only (Proxy.cfg). */
        if(r.tls && !options->same_proxy) {
            if(!options->secure_proxy[0])r.proxy_host=NULL;
            else { r.proxy_host=options->secure_proxy;r.proxy_port=options->secure_port?options->secure_port:options->port; }
        }
        if(r.proxy_host && !strcmp(r.proxy_host,options->proxy) && r.proxy_port==options->port &&
           !ciuki_proxy_basic(proxy_auth,sizeof(proxy_auth),options->proxy_user,options->proxy_password))r.proxy_auth=proxy_auth;
        if(!r.proxy_host)r.proxy_port=0;
    }
    r.port=r.tls?443:80;r.host=host?lwc_string_data(host):"";
    if(port){
        r.port=0;for(const char *s=lwc_string_data(port);*s;s++){
            if(*s<'0'||*s>'9'||r.port>6553){r.port=0;break;}r.port=r.port*10+(unsigned)(*s-'0');
        }
    }
    if(!internet_allowed(options,r.host,INTERNET_CONTENT))f->error=_("This site is blocked by Internet Content settings.");
    else if((post || multipart) && !internet_allowed(options,r.host,INTERNET_FORM))f->error=_("Form submission is disabled for this security zone.");
    if(multipart && !f->error) {
        if(ciuki_multipart(multipart,&form,&r.post_bytes,form_type))f->error=_("Unable to prepare form data within the upload limit.");
        else { r.post=form;r.post_type=form_type; }
    }
    if(nsurl_has_component(url,NSURL_CREDENTIALS))f->error=_("HTTP URL credentials are unsupported.");
    else if(strlen(nsurl_access(url))>CIUKI_HTTP_URL)f->error=_("HTTP URL exceeds 4 KB.");
    else if(nsurl_get(url,NSURL_PATH|NSURL_QUERY,&target,&length)!=NSERROR_OK)f->error=_("Unable to allocate HTTP request URL.");
    /* fx-bc-nw5: stored origin credentials for this URL's protection space
     * (urldb, filled by the core's about:query/auth form), unless the
     * zone's User Authentication setting is Anonymous logon. */
    f->logon=internet_logon_allowed(options,r.host) && !f->omit;
    if(!f->error && f->logon)r.auth=urldb_get_auth_details(url,NULL);
    char languages[200];
    if(!internet_accept_language(options,languages,sizeof(languages)))r.accept_language=languages;
    {
        if(!f->error && !f->omit && internet_allowed(options,r.host,INTERNET_COOKIE))cookie=urldb_get_cookie(url,true);
        r.cookie=cookie;r.target=target?target:"/";
        f->job=ciuki_net_job(&r,http_event,f);
        if(!f->job){free(form);free(target);free(cookie);if(host)lwc_string_unref(host);if(port)lwc_string_unref(port);ciuki_advisor_destroy(&f->advisor);nsurl_unref(f->url);free(f);return NULL;}
        if(f->error){f->job->error=f->error;f->error=NULL;}
        const char *cache_profile=ciuki_chrome_cache_profile();
        bool cacheable=!r.post && !r.options && !r.head && (!r.auth || !*r.auth) && (!r.cookie || !*r.cookie) && !f->job->error;
        f->private_request=!cacheable;
        if(headers)for(unsigned i=0;headers[i];i++) {
            if(!strncasecmp(headers[i],"Authorization:",14) || !strncasecmp(headers[i],"Cookie:",7) || !strncasecmp(headers[i],"Range:",6))f->private_request=true;
            else if(!strncasecmp(headers[i],"Cache-Control:",14) || !strncasecmp(headers[i],"Pragma:",7)) {
                f->force_network=true;
                if(!strncasecmp(headers[i],"Cache-Control:",14))for(const char *p=headers[i]+14;*p;p++)
                    if(!strncasecmp(p,"no-store",8))f->private_request=true;
            }
        }
        cacheable=cacheable && !f->private_request;
        if(cacheable && cache_profile && options->cache_mb && !options->work_offline) {
            f->cache=calloc(1,sizeof(*f->cache));
            if(f->cache && ciuki_offline_begin(f->cache,cache_profile,nsurl_access(url),(size_t)options->cache_mb*1024*1024)) {
                ciuki_offline_finish(f->cache,0);free(f->cache);f->cache=NULL;
            }
        }
    }
    free(form);free(target);free(cookie);if(host)lwc_string_unref(host);if(port)lwc_string_unref(port);
    f->next=jobs;jobs=f;return f;
}
static bool start(void *context)
{
    struct ciuki_fetch *f=context;
    f->waiting=false;
    if(f->error){f->active=true;return true;}
    const struct cp_internet_options *options=ciuki_chrome_internet();
    if(!f->cache_checked && !f->job->error && !options->work_offline) {
        f->cache_checked=true;
        if(offline_start(f,options,false)>0)return true;
    }
    int gate=options->work_offline?-2:ciuki_chrome_network_gate();
    if(!gate) {f->active=f->waiting=true;return true;}
    if(gate==-2) {
        if(f->job->error || offline_start(f,options,true)<0) {f->error=_("This document is not available offline.");f->active=true;}
        return true;
    }
    if(gate<0) {f->error=_("The connection was cancelled.");f->active=true;return true;}
    if(options->pac_url[0] && !f->job->error && !f->routed) {
        int ready=pac_routes(f,options);if(!ready) {f->active=f->waiting=true;return true;}
        if(ready<0) {f->error=_("Automatic proxy configuration failed.");f->active=true;return true;}
        f->source=f->job;f->job=NULL;
        if(!proxy_job(f,options)) {f->error=_("Unable to allocate the proxy request.");f->active=true;return true;}
        f->routed=true;
    }
    if(!ciuki_net_start(network,f->job)) {f->active=f->waiting=true;return true;}
    /* A queued retrieval may not have had a parser when streaming was set. */
    if(f->download_stream && f->job->http)f->job->http->body_limit=CIUKI_HTTP_DOWNLOAD;
    f->active=true;return true;
}
static void abort_fetch(void *context)
{
    struct ciuki_fetch *f=context;f->aborted=true;
    if(f->job)ciuki_net_cancel(f->job);
    if(!in_poll){fetch_remove_from_queues(f->parent);fetch_free(f->parent);}
}
static void free_fetch(void *context)
{
    struct ciuki_fetch *f=context,**link=&jobs;
    while(*link && *link!=f)link=&(*link)->next;
    if(*link)*link=f->next;
    if(f->cache) {ciuki_offline_finish(f->cache,0);free(f->cache);}
    if(f->offline)fclose(f->offline);
    pac_release(f->evaluation);ciuki_net_job_free(f->source);
    ciuki_net_job_free(f->job);ciuki_advisor_destroy(&f->advisor);nsurl_unref(f->url);free(f);
}
static void poll_fetch(lwc_string *scheme)
{
    /* The shared pool is pumped exactly once when core visits both schemes. */
    if(lwc_string_length(scheme)!=4 || in_poll)return;
    in_poll=true;ciuki_net_poll(network);
    for(struct ciuki_fetch *q=jobs;q;q=q->next) {
        if(q->waiting && !q->aborted)start(q);
        if(q->routed && !q->active && !q->aborted && q->job && ciuki_net_start(network,q->job))q->active=true;
        offline_poll(q);
    }
    /* Callbacks may enqueue/abort other jobs: restart after each terminal callback
     * so no cached next pointer can refer to a reentrantly released fetch. */
    for(;;){
        struct ciuki_fetch *f;
        for(f=jobs;f;f=f->next)if((f->active||f->aborted) && (f->error||!f->job||f->job->finished))break;
        if(!f)break;
        if(f->routed && !f->aborted && f->job && f->job->error && f->job->proxy_port && !f->job->transmitted &&
           !f->delivered && (!f->job->http || !f->job->http->status) &&
           (f->job->stage==CIUKI_FETCH_DNS || f->job->stage==CIUKI_FETCH_CONNECT || f->job->io_errno) &&
           f->route+1<f->routes.count) {
            ciuki_net_job_free(f->job);f->job=NULL;f->route++;f->active=false;
            if(!proxy_job(f,ciuki_chrome_internet())) {f->error=_("Unable to allocate the next proxy request.");f->active=true;}
            else if(ciuki_net_start(network,f->job))f->active=true;
            continue;
        }
        bool successful=!f->aborted && !f->error && f->job && !f->job->error && f->terminal==FETCH_FINISHED;
        if(f->cache)ciuki_offline_finish(f->cache,successful);
        if(successful && !f->cached)cache_checked_url(nsurl_access(f->url),true);
        if(f->job && f->job->proxy_auth_required && !f->aborted) {
            extern void ciuki_chrome_proxy_prompt(const char *,unsigned);
            ciuki_chrome_proxy_prompt(f->job->proxy_host,f->job->proxy_port);
        }
        if(!f->aborted && !f->error && f->job && !f->job->error && f->terminal==FETCH_FINISHED && f->advisor.enabled && f->advisor.html) {
            if(!ciuki_advisor_finish(&f->advisor,nsurl_access(f->url))) {
                ciuki_net_failure(f->job,_("Content Advisor refused this page's rating or missing rating."));f->error=f->job->error;
            } else if(f->advisor.bytes) {
                fetch_msg body={.type=FETCH_DATA};body.data.header_or_data.buf=f->advisor.body;body.data.header_or_data.len=f->advisor.bytes;
                f->delivered+=f->advisor.bytes;notify(f,&body);
            }
        }
        fetch_msg msg={.type=f->terminal};
        if(f->error || (f->job && f->job->error)){
            msg.type=FETCH_ERROR;msg.data.error=f->error?f->error:f->job->error;
        } else if(msg.type==FETCH_REDIRECT)msg.data.redirect=f->job->http->location;
        else if(msg.type==FETCH_AUTH)msg.data.auth.realm=f->realm;
        fetch_remove_from_queues(f->parent);
        if(!f->aborted){observe(f);notify(f,&msg);}
        fetch_free(f->parent);
    }
    in_poll=false;
}
static int fdset(lwc_string *scheme,fd_set *read,fd_set *write,fd_set *error)
{
    if(lwc_string_length(scheme)!=4)return -1;
    struct pollfd fds[8];unsigned n=ciuki_net_fds(network,fds);int max=-1;
    for(unsigned i=0;i<n;i++)if(fds[i].fd>=0 && fds[i].fd<FD_SETSIZE){
        if(fds[i].events&POLLIN)FD_SET(fds[i].fd,read);
        if(fds[i].events&POLLOUT)FD_SET(fds[i].fd,write);
        FD_SET(fds[i].fd,error);if(fds[i].fd>max)max=fds[i].fd;
    }
    return max;
}
static void finalise(lwc_string *scheme)
{ (void)scheme;if(references && !--references){ciuki_net_job_free(pac_download.job);free(pac_download.script);memset(&pac_download,0,sizeof(pac_download));ciuki_net_destroy(network);network=NULL;} }
extern int (*ciuki_browser_wait)(int,int);
static int event_wait(int channel,int timeout)
{
    /* The main-turn pump runs before schedule_run(). Do not progress fetchers
     * here: a callback could schedule work after that timeout was computed. */
    struct pollfd fds[11];unsigned count=2;
    fds[0]=(struct pollfd){channel,POLLIN,0};
    fds[1]=(struct pollfd){completion.fd[0],POLLIN,0};
    if(network)count+=ciuki_net_fds(network,fds+2);
    if(&ciuki_help_store && ciuki_help_store>=0) fds[count++]=(struct pollfd){ciuki_help_store,POLLIN,0};
    int r=poll(fds,count,ciuki_net_timeout(network,timeout));
    if(r<0)return r;
    for(unsigned i=0;i<count;i++)if(fds[i].revents&POLLNVAL){errno=EBADF;return -1;}
    if(fds[1].revents&(POLLERR|POLLHUP)){errno=EIO;return -1;}
    if((fds[1].revents&POLLIN) && du_completion_take(&completion))return -1;
    return r;
}
nserror fetch_ciuki_register(void)
{
    nserror help_error=ciuki_help_fetch_register();
    if(help_error!=NSERROR_OK)return help_error;
    if(!completion_live){
        if(du_completion_init(&completion))return NSERROR_NOMEM;
        completion_live=1;
    }
    ciuki_browser_wait=event_wait;
    static const struct fetcher_operation_table operations={initialise,acceptable,setup,start,abort_fetch,free_fetch,poll_fetch,fdset,finalise};
    const char *names[]={"http","https"};
    for(unsigned i=0;i<2;i++){
        lwc_string *scheme;if(lwc_intern_string(names[i],strlen(names[i]),&scheme)!=lwc_error_ok)return NSERROR_NOMEM;
        nserror e=fetcher_add(scheme,ciuki_mail_fetcher(&operations));if(e!=NSERROR_OK){lwc_string_unref(scheme);return e;}   /* fx-mail round 3 */
    }
    return NSERROR_OK;
}
void ciuki_fetch_pump(void)
{
    /* fetch_fdset progresses all fetchers. poll is a readiness bridge only;
     * libnsfb waits on readiness, DNS completion and the real scheduler deadline. */
    if(network)ciuki_net_service_idle(network);
    fd_set read,write,error;int max=-1;
    fetch_fdset(&read,&write,&error,&max);
    ciuki_mail_flush();                                         /* fx-mail round 2: after this turn's link launches */
    struct pollfd fds[FD_SETSIZE];unsigned count=0;
    for(int fd=0;fd<=max && fd<FD_SETSIZE;fd++){
        short events=(FD_ISSET(fd,&read)?POLLIN:0)|(FD_ISSET(fd,&write)?POLLOUT:0);
        if(events)fds[count++]=(struct pollfd){fd,events,0};
    }
    if(count)poll(fds,count,0);
}
