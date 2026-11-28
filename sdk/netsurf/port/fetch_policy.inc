/* Fetcher policy: PAC download/evaluation and offline response replay.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <pthread.h>
#include <netdb.h>
#include <arpa/inet.h>
#ifndef CIUKI_HOST
#include <ciuki/net.h>
#endif
#include "src/kernel/include/ciuki/sha256.h"
static unsigned checked_count;
static unsigned char checked_hash[128][32];
static bool cache_checked_url(const char *url,bool add)
{
    unsigned char hash[32];sha256(url,strlen(url),hash);
    for(unsigned i=0;i<checked_count;i++)if(!memcmp(hash,checked_hash[i],32))return true;
    if(add && checked_count<128)memcpy(checked_hash[checked_count++],hash,32);
    return false;
}
static struct { struct ciuki_job *job; char *script; size_t bytes; int state; bool failed; } pac_download;
struct pac_evaluation {
    unsigned references;int done,result;
    char *script,*url,*host;
    struct ciuki_pac_routes routes;
};
static unsigned pac_workers;
static void pac_release(struct pac_evaluation *t)
{ if(t && __atomic_sub_fetch(&t->references,1,__ATOMIC_ACQ_REL)==0) {free(t->script);free(t->url);free(t->host);free(t);} }
static int pac_resolve(void *ctx,const char *name,char out[16])
{
    (void)ctx;
    if(!*name) {
#ifndef CIUKI_HOST
        struct ciuki_net_state state;
        if(!ciuki_net_status(&state) && state.address_configured && inet_ntop(AF_INET,state.ipv4,out,16))return 0;
        for(unsigned slot=0;slot<2;slot++) {
            struct ciuki_dialup r={.version=1,.size=sizeof(r),.flags=slot?CIUKI_DUN_VPN:0};
            if(!ciuki_dialup_control(CIUKI_DUN_GET,&r) && r.state==CIUKI_DUN_CONNECTED && inet_ntop(AF_INET,&r.address,out,16))return 0;
        }
#endif
        return -1;
    }
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*list=NULL;
    if(strlen(name)>253 || getaddrinfo(name,NULL,&hints,&list))return -1;
    int result=-1;if(list && list->ai_addrlen>=sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *ip=(const void *)list->ai_addr;
        if(inet_ntop(AF_INET,&ip->sin_addr,out,16))result=0;
    }
    freeaddrinfo(list);return result;
}
static void *pac_worker(void *v)
{
    struct pac_evaluation *t=v;t->result=ciuki_pac_evaluate(t->script,strlen(t->script),t->url,t->host,pac_resolve,NULL,&t->routes);
    __atomic_store_n(&t->done,1,__ATOMIC_RELEASE);__atomic_sub_fetch(&pac_workers,1,__ATOMIC_RELAXED);
    /* The active core fetch polls this task; it may outlive a cancelled
     * fetch, so it must not notify a closed/reused completion channel. */
    pac_release(t);return NULL;
}
static bool pac_event(void *v,enum ciuki_http_event e,const void *p,size_t n)
{
    (void)v;
    if(e==CIUKI_HTTP_HEAD)return pac_download.job->http->status==200;
    if(e==CIUKI_HTTP_DATA) {
        if(n>CIUKI_PAC_SCRIPT_MAX-pac_download.bytes || memchr(p,0,n)) {pac_download.failed=true;return false;}
        memcpy(pac_download.script+pac_download.bytes,p,n);pac_download.bytes+=n;pac_download.script[pac_download.bytes]=0;
    }
    return true;
}
static int pac_ready(const char *address)
{
    if(!pac_download.state) {
        nsurl *url=NULL;char *target=NULL;size_t n=0;
        if(nsurl_create(address,&url)!=NSERROR_OK)return -1;
        lwc_string *host=nsurl_get_component(url,NSURL_HOST),*port=nsurl_get_component(url,NSURL_PORT);
        struct ciuki_request r={.host=host?lwc_string_data(host):NULL,.tls=nsurl_get_scheme_type(url)==NSURL_SCHEME_HTTPS};
        r.port=port?(unsigned)strtoul(lwc_string_data(port),NULL,10):r.tls?443:80;
        int invalid=!r.host || (nsurl_get_scheme_type(url)!=NSURL_SCHEME_HTTP && !r.tls) || nsurl_has_component(url,NSURL_CREDENTIALS) ||
            nsurl_get(url,NSURL_PATH|NSURL_QUERY,&target,&n)!=NSERROR_OK;
        r.target=target;
        if(!invalid) {pac_download.script=calloc(1,CIUKI_PAC_SCRIPT_MAX+1);if(pac_download.script)pac_download.job=ciuki_net_job(&r,pac_event,NULL);}
        free(target);if(host)lwc_string_unref(host);if(port)lwc_string_unref(port);nsurl_unref(url);
        pac_download.state=pac_download.job?1:-1;
    }
    if(pac_download.state==1) {
        if(!pac_download.job->started && !ciuki_net_start(network,pac_download.job))return 0;
        if(!pac_download.job->finished)return 0;
        pac_download.state=!pac_download.failed && !pac_download.job->error && pac_download.job->http && pac_download.job->http->done && pac_download.job->http->status==200 && pac_download.bytes?2:-1;
        ciuki_net_job_free(pac_download.job);pac_download.job=NULL;
    }
    return pac_download.state==2?1:-1;
}
static int pac_routes(struct ciuki_fetch *f,const struct cp_internet_options *options)
{
    if(f->routes.count)return 1;
    int ready=pac_ready(options->pac_url);if(ready<=0)return ready;
    if(!f->evaluation) {
        if(__atomic_load_n(&pac_workers,__ATOMIC_RELAXED)>=4)return 0;
        struct pac_evaluation *t=calloc(1,sizeof(*t));if(!t)return -1;
        t->references=1;t->script=strdup(pac_download.script);t->url=strdup(nsurl_access(f->url));t->host=strdup(f->job->host);
        if(!t->script || !t->url || !t->host) {pac_release(t);return -1;}
        /* Fragments are never sent to FindProxyForURL. setup rejects userinfo. */
        char *fragment=strchr(t->url,'#');if(fragment)*fragment=0;
        t->references=2;__atomic_add_fetch(&pac_workers,1,__ATOMIC_RELAXED);pthread_t thread;
        if(pthread_create(&thread,NULL,pac_worker,t)) {__atomic_sub_fetch(&pac_workers,1,__ATOMIC_RELAXED);t->references=1;pac_release(t);return -1;}
        pthread_detach(thread);f->evaluation=t;
    }
    if(!__atomic_load_n(&f->evaluation->done,__ATOMIC_ACQUIRE))return 0;
    if(f->evaluation->result)return -1;
    f->routes=f->evaluation->routes;pac_release(f->evaluation);f->evaluation=NULL;return 1;
}
static bool proxy_job(struct ciuki_fetch *f,const struct cp_internet_options *options)
{
    const struct ciuki_pac_route *route=&f->routes.route[f->route];
    struct ciuki_request r=f->source->pending;char auth[264];r.auth=f->source->auth_userpass;
    r.proxy_host=route->host;r.proxy_port=route->port;r.proxy_auth=NULL;
    if(route->port && !strcmp(route->host,options->proxy) && route->port==options->port &&
       !ciuki_proxy_basic(auth,sizeof(auth),options->proxy_user,options->proxy_password))r.proxy_auth=auth;
    f->job=ciuki_net_job(&r,http_event,f);memset(auth,0,sizeof(auth));return f->job!=NULL;
}
static int offline_start(struct ciuki_fetch *f,const struct cp_internet_options *options,bool offline)
{
    if(f->private_request)return -1;
    if(!offline && f->force_network)return -1;
    if(!offline && (options->cache_check==INTERNET_CACHE_EVERY_VISIT ||
       (options->cache_check==INTERNET_CACHE_ON_START && !cache_checked_url(nsurl_access(f->url),false))))return -1;
    const char *profile=ciuki_chrome_cache_profile();
    f->offline=profile?ciuki_offline_open(profile,nsurl_access(f->url),(size_t)options->cache_mb*1024*1024):NULL;
    if(!f->offline)return -1;
    if(!offline && options->cache_check==INTERNET_CACHE_AUTOMATIC && !ciuki_offline_fresh(f->offline)) {fclose(f->offline);f->offline=NULL;return -1;}
    if(f->cache) {ciuki_offline_finish(f->cache,0);free(f->cache);f->cache=NULL;}
    f->job->http=malloc(sizeof(*f->job->http));if(!f->job->http){fclose(f->offline);f->offline=NULL;return -1;}
    ciuki_http_init(f->job->http,false,http_event,f);f->active=f->cached=true;return 1;
}
static void offline_poll(struct ciuki_fetch *f)
{
    unsigned char bytes[2048];
    if(!f->offline || f->aborted)return;
    size_t n=fread(bytes,1,sizeof(bytes),f->offline);
    bool ok=n?ciuki_http_feed(f->job->http,bytes,n):!ferror(f->offline) && ciuki_http_eof(f->job->http);
    while(ok && ciuki_http_pending(f->job->http))ok=ciuki_http_drain(f->job->http);
    if(!ok || !n || f->job->http->done) {
        if(!ok && !f->error)f->error=_("The offline copy is damaged or unavailable.");
        fclose(f->offline);f->offline=NULL;f->job->finished=true;
    }
}
