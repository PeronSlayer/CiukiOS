/* The exact production fetch event and completion bodies, with real HTTP
 * framing and DOM inspection. Network and llcache callbacks are observable
 * host seams. SPDX-License-Identifier: MIT */
#include "apps/control/internet_options.h"
#include "sdk/netsurf/port/advisor.h"
#include "sdk/netsurf/port/net.h"
#include "sdk/netsurf/port/l10n.h" /* fx-l10n: the extracted fetch_ciuki.c bodies mark their messages */
/* fx-netgaps round 1 (46969c12a): the record carries the PAC route list and the offline cache
 * (resolved through the frontends/framebuffer/ciuki overlay the test makes over sdk/netsurf/port). */
#include "frontends/framebuffer/ciuki/pac.h"
#include "frontends/framebuffer/ciuki/offline_cache.h"
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "content/fetch.h"
#include "netsurf/ssl_certs.h"
#include <assert.h>
#include <stdio.h>
#include "fetch_record.inc"
static struct ciuki_fetch *jobs;
static struct ciuki_net *network;
static bool in_poll;
static struct cp_internet_options options;
static struct pics_custom custom;
static size_t delivered;
static unsigned finished,errors,freed;
static const char url[]="https://fixture.example/page";
void fetch_set_http_code(struct fetch *f,long code) { (void)f;assert(code==200); }
void fetch_set_cookie(struct fetch *f,const char *s) { (void)f;(void)s;assert(0); }
void fetch_send_callback(const fetch_msg *m,struct fetch *f)
{ (void)f;if(m->type==FETCH_DATA)delivered+=m->data.header_or_data.len;else if(m->type==FETCH_FINISHED)finished++;else if(m->type==FETCH_ERROR)errors++; }
void fetch_remove_from_queues(struct fetch *f) { (void)f; }
void fetch_free(struct fetch *f) { assert(jobs && jobs->parent==f);free(jobs->advisor.body);jobs->advisor.body=NULL;jobs=NULL;freed++; }
struct ciuki_tls *ciuki_net_tls(struct ciuki_job *j) { (void)j;return NULL; }
unsigned ciuki_tls_certificates(struct ciuki_tls *t,const unsigned char **d,const struct ciuki_tls_cert **c)
{ (void)t;(void)d;(void)c;assert(0);return 0; }
void ciuki_net_failure(struct ciuki_job *j,const char *s) { j->error=s;j->finished=1; }
void ciuki_net_record(struct ciuki_job *j,enum ciuki_fetch_stage s) { (void)j;(void)s; }
void ciuki_net_poll(struct ciuki_net *n) { (void)n; }
/* fx-bc-nw5: origin authentication accessors of net.c (unused by these pages). */
bool ciuki_net_auth_supported(const struct ciuki_job *j) { (void)j;return false; }
const char *ciuki_net_auth_realm(const struct ciuki_job *j) { (void)j;return NULL; }
void ciuki_chrome_proxy_prompt(const char *h,unsigned p) { (void)h;(void)p;assert(0); }
const struct cp_internet_options *ciuki_chrome_internet(void) { return &options; }
const char *nsurl_access(const nsurl *u) { (void)u;return url; }
nserror nsurl_join(const nsurl *u,const char *r,nsurl **out) { (void)u;(void)r;(void)out;assert(0);return NSERROR_NOMEM; }
enum nsurl_scheme_type nsurl_get_scheme_type(const nsurl *u) { (void)u;return NSURL_SCHEME_HTTPS; }
void nsurl_unref(nsurl *u) { (void)u; }
lwc_string *nsurl_get_component(const nsurl *u,nsurl_component p) { (void)u;(void)p;return NULL; }
static bool trim_cookies(void) { return true; }
/* fx-netgaps round 1: fetch_policy.inc's queue steps. These fixtures are direct fetches: no PAC route
 * (routed false), not waiting for one, no offline copy and no cache writer, so start, proxy_job and the
 * offline cache entry points are never reached; offline_poll returns at once as production does without
 * an offline copy. cache_checked_url records the completed URL (Internet Options "every time you start"). */
static bool start(void *context) { (void)context; assert(0); return false; }
static bool proxy_job(struct ciuki_fetch *f,const struct cp_internet_options *o) { (void)f;(void)o; assert(0); return false; }
static void offline_poll(struct ciuki_fetch *f) { assert(!f->offline); }
static unsigned checked_urls;
static bool cache_checked_url(const char *u,bool add) { assert(!strcmp(u,url) && add); checked_urls++; return false; }
void ciuki_offline_header(struct ciuki_offline_cache *c,const void *b,size_t n) { (void)c;(void)b;(void)n; assert(0); }
void ciuki_offline_data(struct ciuki_offline_cache *c,const void *b,size_t n) { (void)c;(void)b;(void)n; assert(0); }
void ciuki_offline_finish(struct ciuki_offline_cache *c,int ok) { (void)c;(void)ok; assert(0); }
bool ciuki_net_start(struct ciuki_net *n,struct ciuki_job *j) { (void)n;(void)j; assert(0); return false; }
void ciuki_net_job_free(struct ciuki_job *j) { (void)j; assert(0); }
static void observe(struct ciuki_fetch *f) { assert(f->delivered==delivered); }
#include "fetch_notify.inc"
#include "fetch_event.inc"
#include "fetch_poll.inc"
static void response(lwc_string *scheme,const char *body,const char *extra,unsigned unrated,int allow)
{
    struct ciuki_http http;struct ciuki_job job={.http=&http};
    struct ciuki_fetch f={.job=&job,.parent=(struct fetch *)&job,.url=(nsurl *)&job,.active=true,.terminal=FETCH_FINISHED,
        .advisor={.enabled=1,.unrated=unrated,.html=1,.rating=-1,.limits={1,2,3,4}}};
    if(custom.service) { f.advisor.custom[0]=custom;f.advisor.custom_count=1; }
    unsigned checked_before=checked_urls;
    jobs=&f;delivered=finished=errors=freed=0;ciuki_http_init(&http,false,http_event,&f);
    char headers[2048];int n=snprintf(headers,sizeof(headers),"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: %zu\r\n%s\r\n",strlen(body),extra);
    int accepted=1;for(int i=0;accepted && i<n;i++)accepted=ciuki_http_feed(&http,headers+i,1);
    for(size_t i=0;accepted && i<strlen(body);i++)accepted=ciuki_http_feed(&http,body+i,1);
    assert(delivered==0); /* no scripts/content can run before classification */
    job.finished=true;poll_fetch(scheme);assert(freed==1);
    if(allow)assert(!errors && finished==1 && delivered==strlen(body) && checked_urls==checked_before+1);   /* a delivered page is recorded once as checked (fx-netgaps) */
    else assert(errors==1 && !finished && !delivered);
    ciuki_http_destroy(&http);
}
int main(void)
{
    internet_defaults(&options);lwc_string *scheme=NULL;assert(lwc_intern_string("http",4,&scheme)==lwc_error_ok);
    const char *good="<html><head><meta http-equiv='PICS-Label' content='(PICS-1.1 &quot;http://www.rsac.org/ratingsv01.html&quot; l r (n 0 s 0 v 0 l 0))'></head><body>allowed</body></html>";
    response(scheme,good,"",0,1);
    response(scheme,"<html><script>must_not_execute()</script><body>unrated</body></html>","",0,0);
    response(scheme,"<html><body>unrated permitted</body></html>","",1,1);
    response(scheme,"<html><body>rated denied</body></html>","PICS-Label: (PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" l r (n 4 s 0 v 0 l 0))\r\n",1,0);
    response(scheme,"<html><body>wrong scope</body></html>","PICS-Label: (PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" l for \"https://elsewhere.example/\" r (n 0 s 0 v 0 l 0))\r\n",0,0);
    const char *description="((PICS-version 1.1)(rating-system \"https://ratings.example/system\")(rating-service \"https://ratings.example/service\")(category (transmit-as \"risk\")(min 0)(max 4)(integer true)))";
    custom.service=calloc(1,sizeof(*custom.service));assert(custom.service);assert(pics_service_parse(description,strlen(description),custom.service));
    pics_policy_default(custom.service,&custom.policy);custom.policy.categories[0].maximum=2;
    response(scheme,"<meta http-equiv='PICS-Label' content='(PICS-1.1 &quot;https://ratings.example/service&quot; l r (risk 1))'><body>custom accepted","",0,1);
    response(scheme,"<body>custom header accepted","PICS-Label: (PICS-1.1 \"https://ratings.example/service\" l r (risk 1))\r\n",0,1);
    response(scheme,"<body>custom header denied","PICS-Label: (PICS-1.1 \"https://ratings.example/service\" l r (risk 4))\r\n",1,0);
    response(scheme,good,"",0,0); /* default ratings cannot bypass a selected custom service */
    free(custom.service);custom.service=NULL;
    lwc_string_unref(scheme);puts("PASS actual fetch: real byte-fragmented HTTP, no delivery before ratings, exact accepted flush, META/header denial and wrong-scope refusal, installed custom service HTTP/META acceptance/denial and no default-vocabulary bypass");fflush(stdout);
}
