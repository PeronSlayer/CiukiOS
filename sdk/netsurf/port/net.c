/* Eight native socket connections, bounded DNS and nonblocking HTTP/TLS.
 * SPDX-License-Identifier: MIT */
#include "net.h"
#include "dns.h"
#include "proxy.h"
/* fx-bc-nw5: the authentication values are part of this unit, so every
 * build and host harness that compiles or includes net.c has them. */
#include "httpauth.c"
int getentropy(void *,size_t);
#include <limits.h>
#include "logline.h"
#include "l10n.h"
#include "responsive.h"
#include <ciuki/net.h>
#ifdef CIUKI_HOST
int ciuki_devctl(int,uint32_t,void *,uint32_t) __attribute__((weak));
#endif
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
/* fx-nsperf: WAITING holds an admitted job whose socket the system refused
 * for lack of resources; it reconnects to the saved address later. */
enum { EMPTY,RESOLVING,CONNECTING,TRANSFER,IDLE,TUNNEL,WAITING };
struct ciuki_connection {
    int fd;unsigned state,port,origin_port;char host[254];bool secure;
    uint64_t idle_ms,response_ms;
    uint32_t address;uint64_t retry_ms;unsigned refusals;
    struct ciuki_job *job;
    char proxy_host[254],proxy_auth[264];
    char tunnel[4096];size_t tunnel_bytes,tunnel_sent,tunnel_request;
    struct ciuki_tls *tls;
};
/* fx-nsperf (T23 trial 2ca3b0b6): images of one HTTPS page failed at
 * connect with errno 105 (ENOBUFS) about 5 s after NetSurf set them up,
 * five in the same second: each refusal freed its slot, the next queued
 * image took it and was refused too. The CiukiOS socket layer answers
 * ENOBUFS when its TCP objects (32 for the system, closing ones included),
 * its request slots (8) or lwIP's PCBs, netconns, segments or heap run out
 * (src/kernel/net/lwip/sockets.c, lwipopts.h); the browser alone keeps at
 * most CIUKI_NET_SLOTS sockets. A refusal is now a temporary shortage: the
 * job keeps its slot without a socket, the number of sockets the browser
 * opens at once drops to what the system just accepted (at least one), and
 * the connect is retried after 250 ms, doubling to 4 s, within the job's
 * 30 s limit. Each established connection raises the limit by one again. */
#define CIUKI_NET_SLOTS 8
#define CIUKI_NET_IDLE 4          /* keep-alive connections kept, at most 2 per origin */
#define CIUKI_NET_RETRY_MS 250
#define CIUKI_NET_RETRY_MAX_MS 4000
#define CIUKI_NET_TIMEOUT_MS 30000
struct ciuki_net { struct ciuki_dns *dns;struct ciuki_connection connections[CIUKI_NET_SLOTS];const br_x509_trust_anchor *anchors;size_t anchor_count;bool polling;unsigned limit;unsigned next_slot;unsigned char input[CIUKI_HTTP_SLICE]; };
static unsigned connect_retries;
unsigned ciuki_net_connect_retries(void) { return connect_retries; }
/* Pumps that left connections for the next turn (budget reached). */
static unsigned pump_deferrals;
unsigned ciuki_net_pump_deferrals(void) { return pump_deferrals; }
/* fx-nsresponsive round 4: CIUKI_NETSURF_PUMP_BUDGET=0 serves every
 * connection in one pump (the code before round 3; host negative control). */
static bool pump_budget_enabled(void)
{
    static int enabled=-1;
    if(enabled<0){const char *e=getenv("CIUKI_NETSURF_PUMP_BUDGET");enabled=!(e && *e=='0');}
    return enabled;
}
static uint64_t now_ms(void)
{ struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
/* Setup has an absolute bound. Once response bytes arrive, bound inactivity
 * instead: a progressing download can outlive 30 s, including local storage
 * callbacks. Readiness and failed reads never renew this deadline. */
static uint64_t request_deadline(const struct ciuki_connection *c)
{ return (c->response_ms?c->response_ms:c->job->started_ms)+CIUKI_NET_TIMEOUT_MS; }
static unsigned record_id;
static const char *const stages[]={"dns","connect","tls","request","response","redirect","done","error"};
/* fx-11: each failed fetch's error record also goes to C:\SYSTEM\LOGS\
 * NETSURF.LOG (chrome.c, bounded per session), and the exit line carries a
 * fetch summary: a trial's serial capture is not always available, and
 * 423b803a's NETSURF.LOG could not name the failing stage. */
void ciuki_netsurf_log_record(const char *line) __attribute__((weak));
static unsigned fetches_done,fetches_ok,fetch_errors;
static char last_error[48]="none";
size_t ciuki_net_fetch_summary(char *out,size_t bytes)
{
    int n=bytes?snprintf(out,bytes,"fetches=%u fetch_ok=%u fetch_errors=%u last_error=%s",fetches_done,fetches_ok,fetch_errors,last_error):-1;
    if(n<0){if(bytes)out[0]=0;return 0;}
    return (size_t)n<bytes?(size_t)n:bytes-1;
}
__attribute__((format(printf,3,4)))
static int record_line(char *line,size_t size,const char *format,...)
{ va_list ap;va_start(ap,format);int n=ciuki_line_vformat(line,size,format,ap);va_end(ap);return n; }
void ciuki_net_record(struct ciuki_job *j,enum ciuki_fetch_stage stage)
{
    int saved=errno;
    if(stage<CIUKI_FETCH_DONE)j->stage=stage;
    if(j->record_mask&(1u<<stage))return;
    j->record_mask|=1u<<stage;
    uint64_t now=now_ms();struct timespec utc={0};uint32_t days,seconds;
    bool rtc=ciuki_tls_clock(&days,&seconds);
    clock_gettime(CLOCK_REALTIME,&utc);
    char line[CIUKI_LOG_LINE_MAX];
    int n=record_line(line,sizeof(line),"[netsurf] fetch url=%s://%s%s stage=%s code=%u errno=%d tls_err=%d bytes=%zu ms=%llu id=%u at=%s tls_code=%u rtc=%u utc=%lld",
        j->secure?"https":"http",j->host,j->path_prefix,stages[stage],j->http?j->http->status:0,
        j->io_errno,j->tls_engine_error,j->http?j->http->body_bytes:0,
        (unsigned long long)(now>=j->record_ms?now-j->record_ms:0),j->record_id,stages[j->stage],
        (unsigned)j->tls_error,rtc,(long long)utc.tv_sec);
    if(n>0){fflush(stderr);ciuki_write_all(2,line,(size_t)n);}
    if(stage==CIUKI_FETCH_ERROR){
        if(fetch_errors!=UINT_MAX)fetch_errors++;
        snprintf(last_error,sizeof(last_error),"%s:%d:%u",stages[j->stage],j->io_errno,(unsigned)j->tls_error);
        if(n>0 && ciuki_netsurf_log_record)ciuki_netsurf_log_record(line);
    }
    if(stage==CIUKI_FETCH_DONE){
        if(fetches_done!=UINT_MAX)fetches_done++;
        if(!(j->record_mask&(1u<<CIUKI_FETCH_ERROR)) && j->http && j->http->status>=200 && j->http->status<400 && fetches_ok!=UINT_MAX)fetches_ok++;
    }
    errno=saved;
}
void ciuki_net_failure(struct ciuki_job *j,const char *message)
{
    if(j->record_mask&(1u<<CIUKI_FETCH_ERROR))return;
    /* message can already refer to error_text (network state); copy first. */
    char reason[sizeof(j->error_text)];snprintf(reason,sizeof(reason),"%s",message);
    snprintf(j->error_text,sizeof(j->error_text),_("Fetch failed during %s: %.*s"),
        stages[j->stage],(int)sizeof(j->error_text)-48,reason);
    j->error=j->error_text;ciuki_net_record(j,CIUKI_FETCH_ERROR);
}
/* fx-bc-nw5: origin authentication. Like curl with CURLAUTH_ANY (the
 * upstream NetSurf fetcher), a job holding credentials for its URL first
 * asks without them; a 401 is answered here with the preferred offered
 * scheme on the same keep-alive connection, which NTLM requires (MS-NTHT
 * 3.1.5: the NEGOTIATE/CHALLENGE/AUTHENTICATE legs share one connection).
 * Only the final response reaches NetSurf. A final 401 makes the fetcher
 * report FETCH_AUTH with the realm, and the core prompts (llcache.c). */
enum { AUTH_NONE,AUTH_BASIC_SENT,AUTH_DIGEST_SENT,AUTH_NTLM_NEGOTIATE_SENT,AUTH_NTLM_AUTHENTICATE_SENT };
struct ciuki_auth_state {
    struct ciuki_auth_challenge offered;
    char realm[CIUKI_AUTH_FIELD];
    char header[CIUKI_AUTH_HEADER];
    unsigned stage,rounds,nc;
    bool parsed,stale_retry;
    char *base;size_t base_bytes;
};
static void auth_wipe(void *p,size_t n) { volatile unsigned char *v=p;while(n--)*v++=0; }
static struct ciuki_auth_state *auth_state(struct ciuki_job *j)
{ if(!j->auth)j->auth=calloc(1,sizeof(*j->auth));return j->auth; }
static void auth_free(struct ciuki_job *j)
{
    if(j->auth) { free(j->auth->base);auth_wipe(j->auth,sizeof(*j->auth));free(j->auth);j->auth=NULL; }
    if(j->auth_userpass) { auth_wipe(j->auth_userpass,strlen(j->auth_userpass));free(j->auth_userpass);j->auth_userpass=NULL; }
}
const char *ciuki_net_auth_realm(const struct ciuki_job *j)
{
    if(j->auth && j->auth->offered.scheme==CIUKI_AUTH_NTLM)return j->host;
    return j->auth && j->auth->offered.has_realm?j->auth->offered.realm:NULL;
}
bool ciuki_net_auth_supported(const struct ciuki_job *j) { return j->auth && j->auth->offered.scheme!=CIUKI_AUTH_NONE; }
/* The request line of the request as first sent: method and request-target
 * (an absolute URI through a plain HTTP proxy), as RFC 7616 3.4.6 hashes it. */
static bool request_line(const struct ciuki_auth_state *a,char *method,size_t mcap,char *target,size_t tcap)
{
    const char *line=a->base,*end=memchr(line,'\n',a->base_bytes),*space=memchr(line,' ',a->base_bytes);
    if(!end || !space || space>end || end-line<11)return false;
    const char *version=end-10; /* " HTTP/1.1\r" */
    if(memcmp(version," HTTP/1.1\r",10) || version<=space)return false;
    size_t mn=(size_t)(space-line),tn=(size_t)(version-space-1);
    if(mn>=mcap || tn>=tcap)return false;
    memcpy(method,line,mn);method[mn]=0;memcpy(target,space+1,tn);target[tn]=0;return true;
}
static bool auth_plan(struct ciuki_job *j)
{
    struct ciuki_auth_state *a=j->auth;const struct ciuki_auth_challenge *c=&a->offered;
    if(!j->auth_userpass || !c->scheme || a->rounds>=4)return false;
    /* The request-target can be 4 KiB: kept off the 4 KiB stack frames. */
    char user[256],password[256],method[16],*target=malloc(CIUKI_HTTP_URL+1);bool ok=false;
    if(!target || ciuki_auth_split(j->auth_userpass,user,sizeof(user),password,sizeof(password)))goto done;
    if(!a->base) {
        if(!(a->base=malloc(j->request_bytes)))goto done;
        memcpy(a->base,j->request,j->request_bytes);a->base_bytes=j->request_bytes;
    }
    if(!request_line(a,method,sizeof(method),target,CIUKI_HTTP_URL+1))goto done;
    if(c->scheme==CIUKI_AUTH_DIGEST) {
        /* A second Digest 401 means wrong credentials, unless the nonce
         * was only stale (RFC 7616 3.3): then answer once more. */
        if(a->stage==AUTH_DIGEST_SENT && (!c->stale || a->stale_retry))goto done;
        if(a->stage==AUTH_DIGEST_SENT)a->stale_retry=true;
        unsigned char random[16];char cnonce[33];
        if(getentropy(random,sizeof(random)))goto done;
        for(unsigned i=0;i<16;i++)snprintf(cnonce+2*i,3,"%02x",random[i]);
        ok=!ciuki_auth_digest(a->header,sizeof(a->header),c,user,password,method,target,cnonce,++a->nc);
        a->stage=AUTH_DIGEST_SENT;
    } else if(c->scheme==CIUKI_AUTH_NTLM) {
        if(!c->token_bytes && a->stage==AUTH_NONE) { ok=!ciuki_auth_ntlm_negotiate(a->header,sizeof(a->header));a->stage=AUTH_NTLM_NEGOTIATE_SENT; }
        else if(c->token_bytes && a->stage==AUTH_NTLM_NEGOTIATE_SENT) {
            /* IE 5's logon form: "DOMAIN\user"; otherwise no domain. */
            char *slash=strchr(user,'\\');const char *domain="",*name=user;
            if(slash) { *slash=0;domain=user;name=slash+1; }
            /* The computer name as the print spooler reads it; an empty
             * Workstation field is valid (MS-NLMP 2.2.1.3). */
            char workstation[64]="";const char *machine=getenv("COMPUTERNAME");
            if(machine && strlen(machine)<sizeof(workstation))strcpy(workstation,machine);
            for(char *w=workstation;*w;w++)if((unsigned char)*w<33 || (unsigned char)*w>126) { workstation[0]=0;break; }
            unsigned char client[8];if(getentropy(client,sizeof(client)))goto done;
            ok=!ciuki_auth_ntlm_authenticate(a->header,sizeof(a->header),c,name,domain,password,workstation,client,ciuki_auth_filetime((uint64_t)time(NULL)));
            a->stage=AUTH_NTLM_AUTHENTICATE_SENT;
        }
    } else if(c->scheme==CIUKI_AUTH_BASIC && a->stage!=AUTH_BASIC_SENT) {
        ok=!ciuki_auth_basic(a->header,sizeof(a->header),user,password);a->stage=AUTH_BASIC_SENT;
    }
done:
    auth_wipe(user,sizeof(user));auth_wipe(password,sizeof(password));free(target);
    if(ok)a->rounds++;
    return ok;
}
static bool job_event(void *context,enum ciuki_http_event event,const void *data,size_t bytes)
{
    struct ciuki_job *j=context;
    if(j->http->status==401 && event==CIUKI_HTTP_HEADER && bytes>17 && !strncasecmp(data,"WWW-Authenticate:",17)) {
        struct ciuki_auth_state *a=auth_state(j);
        if(a) {
            if(!a->parsed) { memset(&a->offered,0,sizeof(a->offered));a->parsed=true; }
            const char *v=(const char *)data+17;size_t n=bytes-17;
            while(n && (*v==' '||*v=='\t')) { v++;n--; }
            while(n && (v[n-1]=='\r'||v[n-1]=='\n'||v[n-1]==' '||v[n-1]=='\t'))n--;
            (void)ciuki_auth_parse(v,n,&a->offered);
        }
    }
    /* Hold a 401 that may be answered here: only cookies reach the core. */
    if(j->http->status==401 && event==CIUKI_HTTP_HEADER && j->auth_userpass && (!j->auth || j->auth->rounds<4))
        return bytes<=11 || strncasecmp(data,"Set-Cookie:",11) || j->callback(j->context,event,data,bytes);
    if(j->http->status==401 && event==CIUKI_HTTP_HEAD) {
        struct ciuki_auth_state *a=auth_state(j);
        if(a && !a->parsed)memset(&a->offered,0,sizeof(a->offered)); /* no challenge in this 401 */
        if(a)a->parsed=false;
        if(a && auth_plan(j)) { j->auth_retry=true;ciuki_net_record(j,CIUKI_FETCH_RESPONSE);return true; }
    }
    if(j->auth_retry)return true; /* the answered 401's body */
    if(event==CIUKI_HTTP_HEAD && j->proxy_port && j->http->status==407)j->proxy_auth_required=true;
    if(event==CIUKI_HTTP_HEAD || event==CIUKI_HTTP_HEADER)ciuki_net_record(j,CIUKI_FETCH_RESPONSE);
    return j->callback(j->context,event,data,bytes);
}
static bool text(const char *s,size_t limit,bool target)
{
    if(!s)return false;
    size_t n=strnlen(s,limit+1);if(n>limit)return false;
    for(size_t i=0;i<n;i++)if((unsigned char)s[i]<=32 || (unsigned char)s[i]==127 || (target && (s[i]=='#'||s[i]=='\\')))return false;
    return true;
}
static bool append(struct ciuki_job *j,const char *s,size_t n)
{
    if(n>CIUKI_HTTP_HEADERS+CIUKI_HTTP_POST-j->request_bytes)return false;
    if(j->request)memcpy(j->request+j->request_bytes,s,n);j->request_bytes+=n;return true;
}
static bool request(struct ciuki_job *j,const struct ciuki_request *r)
{
    if(!r->host || !*r->host || strlen(r->host)>253 || !r->port || r->port>65535 || !text(r->target,CIUKI_HTTP_URL,true) || r->target[0]!='/')return false;
    for(size_t i=0;r->host[i];i++){
        unsigned c=(unsigned char)r->host[i];
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.'))return false;
    }
    for(size_t i=0;r->host[i];i++){
        unsigned c=(unsigned char)r->host[i];
        j->host[i]=(char)(c>='A'&&c<='Z'?c+32:c);
    }
    j->proxy_port=0;
    if(!r->proxy_host || !*r->proxy_host)j->proxy_host[0]=0;
    if(r->proxy_host && *r->proxy_host) {
        size_t bytes=strlen(r->proxy_host);if(bytes>253 || !r->proxy_port || r->proxy_port>65535)return false;
        for(size_t i=0;i<bytes;i++) { unsigned c=(unsigned char)r->proxy_host[i];if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.'))return false; }
        memmove(j->proxy_host,r->proxy_host,bytes+1);j->proxy_port=r->proxy_port;
    }
    if(!ciuki_proxy_auth_valid(r->proxy_auth))return false;
    if(r->proxy_auth)memmove(j->proxy_auth,r->proxy_auth,strlen(r->proxy_auth)+1);else j->proxy_auth[0]=0;
    j->port=r->port;j->secure=r->tls;j->post=r->post!=NULL;
    size_t post_bytes=r->post_bytes?r->post_bytes:r->post?strlen(r->post):0;
    if(post_bytes>CIUKI_HTTP_POST || (r->post_bytes && !r->post) ||
       (r->post && !r->post_bytes && !text(r->post,CIUKI_HTTP_POST,false)))return false;
    if(r->post_type) {
        /* MIME types contain spaces after semicolons. */
        if(strlen(r->post_type)>100)return false;
        for(const unsigned char *p=(const void *)r->post_type;*p;p++)if(*p<32 || *p>126)return false;
    }
    if(r->cookie && (strlen(r->cookie)>CIUKI_HTTP_LINE || strchr(r->cookie,'\r')||strchr(r->cookie,'\n')))return false;
    char prefix[128];const char *method=r->post?"POST ":r->head?"HEAD ":r->options?"OPTIONS ":"GET ";
    if(!append(j,method,strlen(method)))return false;
    if(j->proxy_port && !r->tls) {
        char authority[280];int n=snprintf(authority,sizeof(authority),"http://%s:%u",j->host,j->port);
        if(n<0 || (size_t)n>=sizeof(authority) || !append(j,authority,(size_t)n))return false;
    }
    if(!append(j,r->target,strlen(r->target)) ||
        !append(j," HTTP/1.1\r\nHost: ",17) || !append(j,j->host,strlen(j->host)))return false; /* l10n-ignore */
    int n;
    if(r->port!=(r->tls?443u:80u)){
        n=snprintf(prefix,sizeof(prefix),":%u",r->port);if(n<0||!append(j,prefix,(size_t)n))return false;
    }
    const char *fixed="\r\nConnection: keep-alive\r\nAccept-Encoding: gzip, deflate\r\nUser-Agent: NetSurf/3.11 (CiukiOS)\r\n"; /* l10n-ignore */
    if(!append(j,fixed,strlen(fixed)))return false;
    if(j->proxy_port && !r->tls && j->proxy_auth[0]) {
        if(!append(j,"Proxy-Authorization: ",21) || !append(j,j->proxy_auth,strlen(j->proxy_auth)) || !append(j,"\r\n",2))return false;
    }
    unsigned fields=4;
    if(r->accept_language && *r->accept_language) {
        /* Internet Options > Languages (IE 5 sends the ordered list with
         * q-values; netsurf/content/fetchers/curl.c sends accept_language). */
        size_t bytes=strlen(r->accept_language);if(bytes>160)return false;
        for(size_t i=0;i<bytes;i++) { unsigned c=(unsigned char)r->accept_language[i];
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c==','||c==';'||c=='='||c=='.'||c=='*'||c==' '))return false; }
        if(!append(j,"Accept-Language: ",17) || !append(j,r->accept_language,bytes) || !append(j,"\r\n",2))return false;
        fields++;
    }
    if(r->cookie && *r->cookie){if(!append(j,"Cookie: ",8)||!append(j,r->cookie,strlen(r->cookie))||!append(j,"\r\n",2))return false;fields++;}
    if(r->headers)for(unsigned i=0;r->headers[i];i++){
        size_t len=strnlen(r->headers[i],CIUKI_HTTP_LINE+1);
        if(++fields>CIUKI_HTTP_FIELDS || len>CIUKI_HTTP_LINE || !strncasecmp(r->headers[i],"Proxy-Authorization:",20) || !ciuki_http_field(r->headers[i],len,true) ||
            !append(j,r->headers[i],len)||!append(j,"\r\n",2))return false;
    }
    if(r->post){
        const char *type=r->post_type?r->post_type:"application/x-www-form-urlencoded";
        if(!append(j,"Content-Type: ",14) || !append(j,type,strlen(type)))return false;
        n=snprintf(prefix,sizeof(prefix),"\r\nContent-Length: %zu\r\n",post_bytes); /* l10n-ignore */
        if(n<0 || (size_t)n>=sizeof(prefix) || !append(j,prefix,(size_t)n))return false;
    }
    if(!append(j,"\r\n",2)||j->request_bytes>CIUKI_HTTP_HEADERS)return false;
    return !r->post || append(j,r->post,post_bytes);
}
/* Pending accounting includes metadata and all caller-owned input copies.
 * NetSurf may fan out resources before any connection slot is available. */
static size_t pending_bytes;
size_t ciuki_net_pending_bytes(void) { return pending_bytes; }
static char *copy_text(char **out,const char *s)
{ if(!s)return NULL;char *p=*out;size_t n=strlen(s)+1;memcpy(p,s,n);*out+=n;return p; }
static void release_pending(struct ciuki_job *j)
{ pending_bytes-=j->pending_charge;j->pending_charge=0;free(j->snapshot);j->snapshot=NULL;memset(&j->pending,0,sizeof(j->pending)); }
struct ciuki_job *ciuki_net_job(const struct ciuki_request *r,ciuki_http_callback cb,void *ctx)
{
    if(sizeof(struct ciuki_job)>CIUKI_NET_PENDING_BUDGET-pending_bytes)return NULL;
    struct ciuki_job *j=calloc(1,sizeof(*j));if(!j)return NULL;
    j->pending_charge=sizeof(*j);pending_bytes+=j->pending_charge;
    j->callback=cb;j->context=ctx;
    j->record_id=++record_id;j->record_ms=now_ms();j->secure=r->tls;j->stage=CIUKI_FETCH_REQUEST;
    /* Invalid input must not inject console records either. */
    if(r->host)for(unsigned i=0;i<sizeof(j->host)-1 && r->host[i];i++){
        unsigned c=(unsigned char)r->host[i];
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.')){
            strcpy(j->host,"invalid-host");break;
        }
        j->host[i]=(char)c;
    }
    const char *path=r->target?r->target:"/";
    for(unsigned i=0;i<sizeof(j->path_prefix)-1 && path[i] && path[i]!='?' && path[i]!='#';i++){
        unsigned c=(unsigned char)path[i];j->path_prefix[i]=(c>32 && c<127)?(char)c:'_';
    }
    if(!request(j,r)){j->error=_("Unsupported or oversized HTTP request (URL, headers, credentials, or form).");return j;}
    if(r->auth && *r->auth && !(j->auth_userpass=strdup(r->auth))){ciuki_net_job_free(j);return NULL;}
    size_t fields=0,bytes=0;
    if(r->headers)while(r->headers[fields])bytes+=strlen(r->headers[fields++])+1;
    bytes+=(fields+1)*sizeof(char *)+strlen(r->target)+1;
    if(r->post)bytes+=(r->post_bytes?r->post_bytes:strlen(r->post))+1;
    if(r->post_type)bytes+=strlen(r->post_type)+1;
    if(r->cookie)bytes+=strlen(r->cookie)+1;
    if(r->accept_language)bytes+=strlen(r->accept_language)+1;
    if(bytes>CIUKI_NET_PENDING_BUDGET-pending_bytes || !(j->snapshot=malloc(bytes))){ciuki_net_job_free(j);return NULL;}
    j->pending_charge+=bytes;pending_bytes+=bytes;j->pending=*r;j->pending.host=j->host;j->pending.proxy_host=j->proxy_host;j->pending.proxy_auth=j->proxy_auth;
    const char **headers=j->snapshot;char *out=(char *)(headers+fields+1);
    for(size_t i=0;i<fields;i++)headers[i]=copy_text(&out,r->headers[i]);headers[fields]=NULL;
    j->pending.headers=headers;j->pending.target=copy_text(&out,r->target);
    if(r->post) {
        size_t n=r->post_bytes?r->post_bytes:strlen(r->post);
        j->pending.post=out;memcpy(out,r->post,n);out[n]=0;out+=n+1;
    }
    j->pending.post_type=copy_text(&out,r->post_type);j->pending.cookie=copy_text(&out,r->cookie);
    j->pending.accept_language=copy_text(&out,r->accept_language);j->pending.auth=NULL;
    return j;
}
void ciuki_net_job_free(struct ciuki_job *j)
{ if(j){release_pending(j);auth_free(j);if(j->http)ciuki_http_destroy(j->http);free(j->http);free(j->request);free(j);} }
static bool admit(struct ciuki_job *j)
{
    size_t bytes=j->request_bytes;
    j->http=malloc(sizeof(*j->http));j->request=malloc(bytes);
    if(!j->http || !j->request){free(j->http);j->http=NULL;free(j->request);j->request=NULL;j->error=_("Unable to allocate HTTP request buffers.");return false;}
    ciuki_http_init(j->http,j->pending.head,job_event,j);
    j->request_bytes=0;
    if(!request(j,&j->pending))j->error=_("Unable to prepare HTTP request.");
    release_pending(j);return !j->error;
}
struct ciuki_net *ciuki_net_create(const br_x509_trust_anchor *anchors,size_t count)
{
    struct ciuki_net *n=calloc(1,sizeof(*n));if(!n)return NULL;
    n->dns=ciuki_dns_create();if(!n->dns){free(n);return NULL;}
    n->anchors=anchors;n->anchor_count=count;
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)n->connections[i].fd=-1;
    return n;
}
static void close_connection(struct ciuki_net *n,struct ciuki_connection *c)
{
    if(c->job){
        if(c->job->error)ciuki_net_failure(c->job,c->job->error);
        ciuki_net_record(c->job,CIUKI_FETCH_DONE);
        if(c->job->dns_token)ciuki_dns_cancel(n->dns,c->job->dns_token);
        c->job->dns_token=0;c->job->connection=NULL;c->job->finished=true;
    }
    if(c->fd>=0)close(c->fd);
    ciuki_tls_free(c->tls);memset(c,0,sizeof(*c));c->fd=-1;
}
void ciuki_net_destroy(struct ciuki_net *n)
{ if(n){for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)close_connection(n,&n->connections[i]);ciuki_dns_destroy(n->dns);free(n);} }
void ciuki_net_cancel(struct ciuki_job *j)
{
    j->cancelled=true;
    if(j->connection && !j->owner->polling)close_connection(j->owner,j->connection);
    else if(!j->started)j->finished=true;
}
/* With no outstanding request, any queued bytes/EOF/error disqualify reuse.
 * Checking the TLS engine first also catches buffered/partial incoming records.
 * Rejecting pending ciphertext conservatively avoids interpreting alerts or
 * application records as a response to the next URL (RFC 9112 section 9.2). */
static bool clean_socket(struct ciuki_connection *c,bool request_queued)
{
    if(c->tls){
        if(ciuki_tls_pending_input(c->tls) || (ciuki_tls_state(c->tls)&BR_SSL_CLOSED))return false;
        /* Before the first transport send, SENDREC may be our queued request.
         * Idle engines must have no pending output either. */
        if(!request_queued && (ciuki_tls_state(c->tls)&BR_SSL_SENDREC))return false;
    }
    struct pollfd fd={c->fd,POLLIN,0};
    int ready=poll(&fd,1,0);
    if(ready<0 || fd.revents)return false;
    unsigned char byte;ssize_t count=recv(c->fd,&byte,1,MSG_PEEK|MSG_DONTWAIT);
    return count<0 && (errno==EAGAIN || errno==EWOULDBLOCK);
}
void ciuki_net_service_idle(struct ciuki_net *n)
{
    uint64_t now=now_ms();
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];
        if(c->state==IDLE && (!now || now-c->idle_ms>=15000 || !clean_socket(c,false)))close_connection(n,c);
    }
}
static bool read_state(struct ciuki_net_state *state)
{
#ifdef CIUKI_HOST
    if(!ciuki_devctl)return false;
#endif
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return false;
    *state=(struct ciuki_net_state){.version=CIUKI_NET_VERSION,.size=sizeof(*state)};
    int result=ciuki_devctl(fd,NET_GET_STATE,state,sizeof(*state));close(fd);
    return !result;
}
static bool offline(void)
{
    struct ciuki_net_state state;
    return read_state(&state) && !state.address_configured;
}
/* Outcome of this browser's last DNS lookup (numeric and loopback hosts
 * never ask the resolver). */
enum { DNS_UNTRIED,DNS_ANSWERED,DNS_FAILED };
static int dns_outcome;
static unsigned state_kind(const struct ciuki_net_state *s)
{
    if(!s->present)return 1;
    if(s->state!=CIUKI_NET_RUNNING)return 2;
    if(s->link==CIUKI_NET_LINK_DOWN)return 3;
    if(!s->address_configured)return 4;
    return dns_outcome==DNS_ANSWERED?6:dns_outcome==DNS_FAILED?7:5;
}
const char *ciuki_net_state_word(void)
{
    static const char *const words[]={"unknown","no-adapter","stopped","no-link","no-address","address","dns-ok","dns-failed"};
    struct ciuki_net_state s;
    return words[read_state(&s)?state_kind(&s):0];
}
size_t ciuki_net_state_text(char *out,size_t bytes)
{
    struct ciuki_net_state s;int n=0;
    if(!bytes)return 0;
    out[0]=0;
    if(!read_state(&s))return 0;
    char driver[sizeof(s.driver)+1],reason[sizeof(s.reason)+1];
    memcpy(driver,s.driver,sizeof(s.driver));driver[sizeof(s.driver)]=0;
    memcpy(reason,s.reason,sizeof(s.reason));reason[sizeof(s.reason)]=0;
    for(char *c=driver;*c;c++)if((unsigned char)*c<32 || (unsigned char)*c>126)*c='?';
    for(char *c=reason;*c;c++)if((unsigned char)*c<32 || (unsigned char)*c>126)*c='?';
    switch(state_kind(&s)){
    case 1:n=snprintf(out,bytes,"%s",_("Network: no network adapter is active."));break;
    case 2:n=snprintf(out,bytes,s.state==CIUKI_NET_QUARANTINED?_("Network: the %s adapter is disabled after a fault (%s)."):_("Network: the %s adapter is stopped (%s)."),driver,reason);break;
    case 3:n=snprintf(out,bytes,_("Network: the %s adapter has no link; check the cable."),driver);break;
    case 4:n=snprintf(out,bytes,s.link==CIUKI_NET_LINK_UP?_("Network: no address yet (%s, link up); waiting for a DHCP server."):_("Network: no address yet (%s, link unknown); waiting for a DHCP server."),driver);break;
    default:
        n=snprintf(out,bytes,dns_outcome==DNS_ANSWERED?_("Network: address %u.%u.%u.%u (%s); DNS ok."):dns_outcome==DNS_FAILED?_("Network: address %u.%u.%u.%u (%s); DNS lookups failing."):_("Network: address %u.%u.%u.%u (%s); DNS not tried yet."),
            s.ipv4[0],s.ipv4[1],s.ipv4[2],s.ipv4[3],driver);
    }
    if(n<0){out[0]=0;return 0;}
    return (size_t)n<bytes?(size_t)n:bytes-1;
}
/* Network failures and the readiness page carry the network state. */
static void network_message(struct ciuki_job *j,const char *message)
{
    char state[224];
    if(!ciuki_net_state_text(state,sizeof(state))){j->error=message;return;}
    snprintf(j->error_text,sizeof(j->error_text),"%s %s",message,state);
    j->error=j->error_text;
}
static void tls_failure(struct ciuki_job *j)
{
    const char *message=ciuki_tls_describe(j->tls_error,j->tls_message,sizeof(j->tls_message));
    if(j->tls_error==CIUKI_TLS_NOT_READY)network_message(j,message);else j->error=message;
}
static bool loopback_name(const char *host)
{ return !strcasecmp(host,"localhost") || !strcasecmp(host,"localhost."); }
static bool origin(const struct ciuki_connection *c,const struct ciuki_job *j)
{ return c->state && c->origin_port==j->port && c->port==(j->proxy_port?j->proxy_port:j->port) && c->secure==j->secure && !strcmp(c->host,j->host) && !strcmp(c->proxy_host,j->proxy_host) && !strcmp(c->proxy_auth,j->proxy_auth); }
static void io_error(struct ciuki_job *j,int error)
{
    j->io_errno=error;
    network_message(j,error==ENETDOWN||error==ENETUNREACH||error==EADDRNOTAVAIL?_("Offline: no usable network address or route."):
        error==ECONNREFUSED?_("The server refused the connection."):error==ETIMEDOUT?_("The network request timed out (30 seconds without response progress)."):_("The network connection failed."));
}
static unsigned open_sockets(const struct ciuki_net *n)
{ unsigned count=0;for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)if(n->connections[i].fd>=0)count++;return count; }
/* n->limit is 0 until the system refuses a socket, then the number of
 * sockets the browser may hold. */
static bool at_limit(const struct ciuki_net *n) { return n->limit && open_sockets(n)>=n->limit; }
static bool refused_for_resources(int error)
{ return error==ENOBUFS || error==ENOMEM || error==EAGAIN || error==EMFILE || error==ENFILE; }
/* Wait for a socket: the next attempt is due at retry_ms, and only below
 * the browser's current socket limit. */
static void wait_for_socket(struct ciuki_connection *c,uint64_t delay)
{ c->state=WAITING;c->retry_ms=now_ms()+delay; }
static bool open_connection(struct ciuki_net *n,struct ciuki_connection *c,uint32_t address)
{
    struct ciuki_job *j=c->job;
    ciuki_net_record(j,CIUKI_FETCH_CONNECT);
    c->address=address;
    if(at_limit(n)){wait_for_socket(c,0);return true;}
    c->fd=socket(AF_INET,SOCK_STREAM,0);
    int r=c->fd<0?-1:0;
    if(!r){
        int flags=fcntl(c->fd,F_GETFL,0);
        if(flags<0||fcntl(c->fd,F_SETFL,flags|O_NONBLOCK)<0){io_error(j,errno);return false;}
        struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons((uint16_t)c->port);a.sin_addr.s_addr=address;
        r=connect(c->fd,(struct sockaddr *)&a,sizeof(a));
        if(r<0 && (errno==EINPROGRESS || errno==EALREADY || errno==EINTR))r=0;
    }
    if(r<0){
        int error=errno;
        if(!refused_for_resources(error) || now_ms()-j->started_ms>=CIUKI_NET_TIMEOUT_MS){io_error(j,error);return false;}
        /* The system is out of sockets or buffers: give this one back, open
         * no more than are open now and try again later; the retry first
         * closes a kept-alive connection no waiting job can use. */
        if(c->fd>=0)close(c->fd);
        c->fd=-1;
        unsigned open=open_sockets(n);
        n->limit=open?open:1;
        uint64_t delay=(uint64_t)CIUKI_NET_RETRY_MS<<(c->refusals<4?c->refusals:4);
        if(delay>CIUKI_NET_RETRY_MAX_MS)delay=CIUKI_NET_RETRY_MAX_MS;
        c->refusals++;j->io_errno=error;
        if(connect_retries!=UINT_MAX)connect_retries++;
        if(c->refusals==1){
            /* Not a fetch stage record: the fetch goes on. The session's
             * first wait also reaches NETSURF.LOG. */
            static bool logged;
            char line[CIUKI_LOG_LINE_MAX];
            int count=record_line(line,sizeof(line),"[netsurf] connect-wait url=%s://%s%s errno=%d id=%u open=%u limit=%u retry_ms=%llu",
                j->secure?"https":"http",j->host,j->path_prefix,error,j->record_id,open,n->limit,(unsigned long long)delay);
            if(count>0){
                fflush(stderr);ciuki_write_all(2,line,(size_t)count);
                if(!logged && ciuki_netsurf_log_record){logged=true;ciuki_netsurf_log_record(line);}
            }
        }
        wait_for_socket(c,delay);return true;
    }
    c->tunnel_bytes=c->tunnel_sent=c->tunnel_request=0;
    c->state=CONNECTING;return true;
}
static bool resolve(struct ciuki_net *n,struct ciuki_connection *c)
{
    struct in_addr address;
    const char *host=c->job->proxy_port?c->job->proxy_host:c->job->host;
    c->state=RESOLVING;
    ciuki_net_record(c->job,CIUKI_FETCH_DNS);
    if(inet_pton(AF_INET,host,&address)==1)return open_connection(n,c,address.s_addr);
    c->job->dns_token=ciuki_dns_submit(n->dns,host);
    return true;
}
bool ciuki_net_start(struct ciuki_net *n,struct ciuki_job *j)
{
    if(j->started)return true;
    ciuki_net_service_idle(n);
    if(j->cancelled){j->started=j->finished=true;return true;}
    if(j->secure){
        uint32_t days,seconds;
        if(!ciuki_tls_clock(&days,&seconds)){j->stage=CIUKI_FETCH_TLS;j->tls_error=CIUKI_TLS_CLOCK;j->error=ciuki_tls_message(j->tls_error);}
    }
    if(j->error){ciuki_net_record(j,j->stage);ciuki_net_failure(j,j->error);ciuki_net_record(j,CIUKI_FETCH_DONE);release_pending(j);j->started=j->finished=true;return true;}
    struct ciuki_connection *slot=NULL,*idle=NULL;unsigned active=0;
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];
        if(origin(c,j)){
            if(c->job)active++;
            else if(c->state==IDLE)idle=c;
        }
        if(!c->state)slot=c;
    }
    if(active>=2)return false;
    if(idle)slot=idle;
    if(!slot)for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)if(n->connections[i].state==IDLE){slot=&n->connections[i];close_connection(n,slot);break;}
    if(!slot)return false;
    if(!admit(j)){ciuki_net_failure(j,j->error);ciuki_net_record(j,CIUKI_FETCH_DONE);release_pending(j);j->started=j->finished=true;return true;}
    j->started=true;j->started_ms=now_ms();j->owner=n;j->connection=slot;slot->job=j;slot->response_ms=0;
    if(!idle)slot->state=RESOLVING;
    if(!j->started_ms){j->error=_("Monotonic system clock is unavailable.");return true;}
    if(idle){j->pooled=true;slot->state=TRANSFER;return true;}
    slot->origin_port=j->port;slot->port=j->proxy_port?j->proxy_port:j->port;memcpy(slot->proxy_host,j->proxy_host,sizeof(slot->proxy_host));memcpy(slot->proxy_auth,j->proxy_auth,sizeof(slot->proxy_auth));slot->secure=j->secure;memcpy(slot->host,j->host,sizeof(slot->host));
    /* Refuse invalid clock/entropy before DNS or any TLS network traffic. */
    if(j->secure){
        slot->tls=ciuki_tls_create(j->host,n->anchors,n->anchor_count,&j->tls_error);
        if(!slot->tls){ciuki_net_record(j,CIUKI_FETCH_TLS);tls_failure(j);return true;}
    }
    resolve(n,slot);return true;
}
/* A job waiting for a socket takes an idle keep-alive connection of its
 * origin instead (HTTP/1.1 persistent connection reuse, RFC 9112 9.3). */
static bool reuse_idle(struct ciuki_net *n,struct ciuki_connection *waiting)
{
    struct ciuki_job *j=waiting->job;
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];
        if(c==waiting || c->state!=IDLE || !origin(c,j))continue;
        if(waiting->fd>=0)close(waiting->fd);
        ciuki_tls_free(waiting->tls);memset(waiting,0,sizeof(*waiting));waiting->fd=-1;
        j->pooled=true;j->connection=c;c->job=j;c->state=TRANSFER;c->response_ms=0;
        return true;
    }
    return false;
}
/* A kept-alive connection that no waiting job can use, to close when the
 * browser is at its socket limit. */
static struct ciuki_connection *unwanted_idle(struct ciuki_net *n)
{
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];bool wanted=false;
        if(c->state!=IDLE)continue;
        for(unsigned k=0;k<CIUKI_NET_SLOTS;k++)
            if(n->connections[k].state==WAITING && origin(c,n->connections[k].job))wanted=true;
        if(!wanted)return c;
    }
    return NULL;
}
/* Sends the request again with the planned Authorization field: on the
 * same connection when the 401 left it reusable, else on a new one (never
 * for the NTLM AUTHENTICATE leg, which is valid only on its connection). */
static bool auth_restart(struct ciuki_net *n,struct ciuki_connection *c)
{
    struct ciuki_job *j=c->job;struct ciuki_auth_state *a=j->auth;
    bool reusable=ciuki_http_reusable(j->http) && j->sent==j->request_bytes;
    j->auth_retry=false;
    if(!reusable && a->stage==AUTH_NTLM_AUTHENTICATE_SENT) {
        j->error=_("The server closed the connection during NTLM authentication.");return false;
    }
    const char *eol=memchr(a->base,'\n',a->base_bytes);
    size_t line=(size_t)(eol-a->base)+1,field=strlen(a->header);
    size_t total=a->base_bytes+15+field+2;
    char *next=malloc(total);if(!next) { j->error=_("Unable to allocate HTTP request buffers.");return false; }
    memcpy(next,a->base,line);memcpy(next+line,"Authorization: ",15);memcpy(next+line+15,a->header,field);
    memcpy(next+line+15+field,"\r\n",2);memcpy(next+line+17+field,a->base+line,a->base_bytes-line);
    auth_wipe(a->header,sizeof(a->header));
    if(j->request) { auth_wipe(j->request,j->request_bytes);free(j->request); }
    j->request=next;j->request_bytes=total;j->sent=0;j->transmitted=false;
    bool head=j->http->head;size_t limit=j->http->body_limit;
    ciuki_http_destroy(j->http);ciuki_http_init(j->http,head,job_event,j);j->http->body_limit=limit;
    c->response_ms=0;j->started_ms=now_ms();
    if(reusable) { j->pooled=true;c->state=TRANSFER;return true; }
    j->pooled=false;
    if(c->fd>=0)close(c->fd);
    c->fd=-1;ciuki_tls_free(c->tls);c->tls=NULL;
    if(j->secure) { c->tls=ciuki_tls_create(j->host,n->anchors,n->anchor_count,&j->tls_error);if(!c->tls) { tls_failure(j);return false; } }
    return resolve(n,c);
}
static void finish(struct ciuki_net *n,struct ciuki_connection *c)
{
    struct ciuki_job *j=c->job;
    if(j->auth_retry && !j->error && !j->cancelled && auth_restart(n,c))return;
    if(j->error)ciuki_net_failure(j,j->error);
    ciuki_net_record(j,CIUKI_FETCH_DONE);
    bool keep=!j->cancelled && !j->error && j->sent==j->request_bytes && ciuki_http_reusable(j->http);
    unsigned idle=0,same=0;
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)if(n->connections[i].state==IDLE){idle++;if(origin(&n->connections[i],j))same++;}
    if(keep && idle<CIUKI_NET_IDLE && same<2){
        j->finished=true;j->connection=NULL;c->job=NULL;c->state=IDLE;c->idle_ms=now_ms();
        for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)
            if(n->connections[i].state==WAITING && origin(c,n->connections[i].job) && reuse_idle(n,&n->connections[i]))break;
    }
    else close_connection(n,c);
}
static void tunnel(struct ciuki_connection *c)
{
    struct ciuki_job *j=c->job;
    if(!c->tunnel_request) {
        int n=ciuki_proxy_connect_request(c->tunnel,sizeof(c->tunnel),j->host,j->port,j->proxy_auth);
        if(n<0) { j->error=_("Invalid proxy CONNECT request.");return; }c->tunnel_request=(size_t)n;
    }
    if(c->tunnel_sent<c->tunnel_request) {
        ssize_t n=send(c->fd,c->tunnel+c->tunnel_sent,c->tunnel_request-c->tunnel_sent,MSG_NOSIGNAL);
        if(n<0) { if(errno!=EAGAIN && errno!=EINTR)io_error(j,errno);return; }
        if(!n) { io_error(j,ECONNRESET);return; }c->tunnel_sent+=(size_t)n;return;
    }
    ssize_t n=recv(c->fd,c->tunnel+c->tunnel_bytes,sizeof(c->tunnel)-c->tunnel_bytes,MSG_DONTWAIT);
    if(n<0) { if(errno!=EAGAIN && errno!=EINTR)io_error(j,errno);return; }
    if(!n) { io_error(j,ECONNRESET);return; }c->tunnel_bytes+=(size_t)n;
    int result=ciuki_proxy_connect_response(c->tunnel,c->tunnel_bytes);
    if(result<0) {
        j->proxy_auth_required=result==-407;
        j->error=result==-407?_("Proxy authentication required. Enter credentials and retry."):_("The proxy refused or malformed the CONNECT tunnel.");
    }
    else if(result>0) { memset(c->tunnel,0,sizeof(c->tunnel));c->state=TRANSFER;ciuki_net_record(j,CIUKI_FETCH_TLS); }
}
static void transfer(struct ciuki_connection *c,unsigned char *buffer)
{
    struct ciuki_job *j=c->job;size_t budget=CIUKI_HTTP_SLICE;
    if(j->pooled && !j->transmitted && !clean_socket(c,j->sent!=0)){io_error(j,ECONNRESET);return;}
    if(ciuki_http_pending(j->http)){
        ciuki_http_drain(j->http);
        c->response_ms=now_ms();
        if(j->http->error)j->error=j->http->error;
        if(j->http->cancelled)j->cancelled=true;
        return;
    }
    if(c->tls){
        /* fx-chunked: BearSSL holds one record at a time (recvrec exposes
         * only the current record; RECVAPP blocks further input until the
         * plaintext is acknowledged), so one pump yields at most one record.
         * Feeding a single record per UI turn made the turn count follow the
         * server's record pattern, not the bytes: the acceptance fixture's
         * chunked route writes each 4 KiB block as three records (size line,
         * data, CRLF) and ran at a fifth of the Content-Length rate until the
         * server timed out. Keep pumping and feeding records until this
         * turn's 16 KiB wire budget is spent, the socket has nothing more,
         * the parser holds a pending slice, the response ends, or 16 KiB of
         * decoded body has been delivered: the same per-turn bound as the
         * plain-HTTP read below. */
        size_t delivered=j->http->body_bytes;
        for(;;){
            /* fx-nsresponsive round 3: the BearSSL engine's share of the turn */
            unsigned work=ciuki_work_begin(CIUKI_WORK_TLS);
            j->tls_error=ciuki_tls_pump(c->tls,c->fd,&budget,&j->transmitted);
            ciuki_work_end(work);
            j->tls_engine_error=ciuki_tls_engine_error(c->tls);
            if(j->tls_error==CIUKI_TLS_IO)j->io_errno=errno;
            if(j->tls_error==CIUKI_TLS_EOF){ciuki_http_eof(j->http);j->tls_error=CIUKI_TLS_OK;if(j->http->error)j->error=j->http->error;return;}
            if(j->tls_error){j->error=ciuki_tls_message(j->tls_error);return;}
            /* The pump may have decrypted application data since the first idle
             * check. Plaintext submission alone does not make it our response. */
            if(j->pooled && !j->transmitted && !clean_socket(c,j->sent!=0)){io_error(j,ECONNRESET);return;}
            size_t bytes;unsigned char *out=ciuki_tls_write(c->tls,&bytes);
            if(out && j->sent<j->request_bytes){
                ciuki_net_record(j,CIUKI_FETCH_REQUEST);
                size_t count=j->request_bytes-j->sent;if(count>bytes)count=bytes;if(count>CIUKI_HTTP_SLICE)count=CIUKI_HTTP_SLICE;
                memcpy(out,j->request+j->sent,count);j->sent+=count;ciuki_tls_write_ack(c->tls,count);ciuki_tls_flush(c->tls);
            }
            const unsigned char *in=ciuki_tls_read(c->tls,&bytes);
            if(!in || !bytes)break;
            if(!j->transmitted){io_error(j,ECONNRESET);return;}
            if(bytes>CIUKI_HTTP_SLICE)bytes=CIUKI_HTTP_SLICE;
            j->stage=CIUKI_FETCH_RESPONSE;
            ciuki_http_feed(j->http,in,bytes);ciuki_tls_read_ack(c->tls,bytes);c->response_ms=now_ms();
            if(j->http->error || j->http->cancelled || j->http->done || ciuki_http_pending(j->http) || !budget ||
               j->http->body_bytes-delivered>=CIUKI_HTTP_SLICE)break;
            /* fx-nsresponsive round 4: a UI slice point after every record
             * (decryption, inflate and the content handlers' share) */
            static unsigned record_slices;
            ciuki_turn_slice_every(&record_slices,0);
        }
    } else {
        if(j->sent<j->request_bytes){
            ciuki_net_record(j,CIUKI_FETCH_REQUEST);
            size_t count=j->request_bytes-j->sent;if(count>budget)count=budget;
            ssize_t r=send(c->fd,j->request+j->sent,count,MSG_NOSIGNAL);
            if(r>0){j->transmitted=true;j->sent+=(size_t)r;budget-=(size_t)r;}
            else if(r<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR){io_error(j,errno);return;}
        }
        if(budget){
            ssize_t r=recv(c->fd,buffer,budget,0);
            if(r>0){if(!j->transmitted){io_error(j,ECONNRESET);return;}j->stage=CIUKI_FETCH_RESPONSE;ciuki_http_feed(j->http,buffer,(size_t)r);c->response_ms=now_ms();}
            else if(!r)ciuki_http_eof(j->http);
            else if(errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR){io_error(j,errno);return;}
        }
    }
    if(j->http->error)j->error=j->http->error;
    if(j->http->cancelled)j->cancelled=true;
}
void ciuki_net_poll(struct ciuki_net *n)
{
    if(n->polling)return;n->polling=true;
    ciuki_net_service_idle(n);
    /* fx-nsresponsive round 3: each connection's turn hands up to 16 KiB to
     * the content handlers (HTML and CSS parse, script and image data); with
     * eight connections and TLS one pump took 575 ms on the T23 (da2b6d17).
     * After CIUKI_PUMP_BUDGET_NS of the pump phase, the remaining
     * connections wait for the next turn, which starts with the first of
     * them (round robin, so none starves); the turn in between handles
     * input and paints. Their sockets and decrypted records still wake the
     * wait (ciuki_net_fds, ciuki_net_timeout). */
    unsigned start=n->next_slot%CIUKI_NET_SLOTS,worked=0;
    n->next_slot=(start+1)%CIUKI_NET_SLOTS;
    for(unsigned k=0;k<CIUKI_NET_SLOTS;k++){
        unsigned i=(start+k)%CIUKI_NET_SLOTS;
        struct ciuki_connection *c=&n->connections[i];struct ciuki_job *j=c->job;
        if(c->state==IDLE)continue;
        if(!j)continue;
        if(worked && pump_budget_enabled() && ciuki_turn_phase_elapsed_ns && ciuki_turn_phase_elapsed_ns()>=CIUKI_PUMP_BUDGET_NS){
            n->next_slot=i;pump_deferrals++;break;
        }
        /* Browser area round 4: a held command cancels the operation; the
         * other connections wait for the turn after it (responsive.h) */
        if(worked && ciuki_turn_cancel_pending && ciuki_turn_cancel_pending()){
            n->next_slot=i;pump_deferrals++;
            if(ciuki_turn_cancel_done)ciuki_turn_cancel_done(CIUKI_CANCEL_PUMP);
            break;
        }
        uint64_t now=now_ms();
        if(!j->error && now>=request_deadline(c))io_error(j,ETIMEDOUT);
        if(!j->error && !j->cancelled && c->state==RESOLVING){
            uint32_t address;int error;
            if(!j->dns_token)j->dns_token=ciuki_dns_submit(n->dns,j->proxy_port?j->proxy_host:j->host);
            if(j->dns_token && ciuki_dns_result(n->dns,j->dns_token,&address,&error)){
                j->dns_token=0;
                j->io_errno=error;
                if(!loopback_name(j->host))dns_outcome=error?DNS_FAILED:DNS_ANSWERED;
                if(error){
                    if(!loopback_name(j->host) && offline())io_error(j,ENETDOWN);
                    else if(error==EHOSTUNREACH)network_message(j,_("DNS lookup failed: the server name could not be resolved."));
                    else io_error(j,error);
                }
                else open_connection(n,c,address);
            }
        }
        if(!j->error && !j->cancelled && c->state==CONNECTING){
            struct pollfd fd={c->fd,POLLOUT,0};int r=poll(&fd,1,0);
            if(r<0 && errno!=EINTR)io_error(j,errno);
            else if(r>0){int error=0;socklen_t bytes=sizeof(error);
                if(getsockopt(c->fd,SOL_SOCKET,SO_ERROR,&error,&bytes))io_error(j,errno);
                else if(error)io_error(j,error);
                else {
                    j->io_errno=0;
                    c->state=j->secure && j->proxy_port?TUNNEL:TRANSFER;if(c->tls && c->state==TRANSFER)ciuki_net_record(j,CIUKI_FETCH_TLS);
                    if(n->limit && ++n->limit>=CIUKI_NET_SLOTS)n->limit=0;
                }
            }
        }
        if(!j->error && !j->cancelled && c->state==WAITING && !reuse_idle(n,c) && now>=c->retry_ms){
            struct ciuki_connection *idle=at_limit(n)?unwanted_idle(n):NULL;
            if(idle)close_connection(n,idle);
            if(!at_limit(n))open_connection(n,c,c->address);
        }
        if(c->state==EMPTY)continue; /* the job moved to a kept-alive connection */
        if(!j->error && !j->cancelled && c->state==TUNNEL)tunnel(c);
        if(!j->error && !j->cancelled && c->state==TRANSFER){transfer(c,n->input);worked++;}
        /* A stale idle socket can be retried once, only for idempotent methods
         * before receiving any response byte. Never replay a POST. */
        if(j->error && j->pooled && !j->post && !j->retried && !j->http->header_bytes && !j->cancelled){
            j->retried=true;j->pooled=false;j->sent=0;j->transmitted=false;j->error=NULL;j->tls_error=CIUKI_TLS_OK;
            j->io_errno=0;j->tls_engine_error=0;
            bool head=j->http->head;
            ciuki_http_destroy(j->http);ciuki_http_init(j->http,head,job_event,j);
            if(c->fd>=0)close(c->fd);c->fd=-1;ciuki_tls_free(c->tls);c->tls=NULL;
            if(j->secure){c->tls=ciuki_tls_create(j->host,n->anchors,n->anchor_count,&j->tls_error);if(!c->tls)tls_failure(j);}
            if(!j->error)resolve(n,c);
        }
        if(j->error||j->cancelled||j->http->done)finish(n,c);
    }
    n->polling=false;
}
void ciuki_net_notify(struct ciuki_net *n,void (*notify)(void *),void *ctx)
{ if(n)ciuki_dns_notify(n->dns,notify,ctx); }
/* Real request/keepalive expiry, including DNS with no socket yet. */
int ciuki_net_timeout(struct ciuki_net *n,int timeout)
{
    if(!n)return timeout;
    uint64_t now=now_ms();
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];uint64_t end;
        if(c->state==IDLE)end=c->idle_ms+15000;
        else if(c->job)end=request_deadline(c);
        else continue;
        /* A wait that is due runs as soon as a socket is free; one blocked by
         * the limit wakes with the connection that frees it. */
        if(c->state==WAITING && c->retry_ms>now && c->retry_ms<end)end=c->retry_ms;
        if(c->state==WAITING && c->retry_ms<=now && (!at_limit(n) || unwanted_idle(n)))end=now;
        uint64_t left=end>now?end-now:0;
        /* Decrypted plaintext or read-ahead ciphertext is work for the next
         * turn that no socket readiness will announce (fx-chunked). */
        if(c->job && c->tls && ((ciuki_tls_state(c->tls)&BR_SSL_RECVAPP) || ciuki_tls_buffered(c->tls)))left=0;
        if(timeout<0 || left<(unsigned)timeout)timeout=left>INT_MAX?INT_MAX:(int)left;
    }
    return timeout;
}
unsigned ciuki_net_fds(struct ciuki_net *n,struct pollfd fds[8])
{
    unsigned count=0;
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++){
        struct ciuki_connection *c=&n->connections[i];if(c->fd<0)continue;
        short events=POLLIN;
        if(c->state==CONNECTING)events=POLLOUT;
        else if(c->state==TUNNEL) { if(!c->tunnel_request || c->tunnel_sent<c->tunnel_request)events|=POLLOUT; }
        else if(c->tls){if(ciuki_tls_state(c->tls)&BR_SSL_SENDREC)events|=POLLOUT;}
        else if(c->job && c->job->sent<c->job->request_bytes)events|=POLLOUT;
        fds[count++]=(struct pollfd){c->fd,events,0};
    }
    return count;
}
struct ciuki_tls *ciuki_net_tls(struct ciuki_job *j) { return j->connection?j->connection->tls:NULL; }
