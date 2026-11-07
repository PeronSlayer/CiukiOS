/* Actual patched upstream form_submit with deterministic DOM/navigation seams.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/internet_options.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
enum { NSERROR_OK,NSERROR_PERMISSION,NSERROR_NOMEM,method_GET,method_POST_URLENC,method_POST_MULTIPART,NSURL_HOST,BW_NAVIGATE_HISTORY };
typedef int nserror;
typedef struct nsurl { const char *host; } nsurl;
typedef struct { const char *data; } lwc_string;
struct browser_window { int unused; };
struct form_control { int unused; };
struct form { const char *action;int method; };
struct fetch_multipart_data { int unused; };
static unsigned allocations,navigations,encodings;
static struct cp_internet_options policy;
bool ciuki_chrome_forms(const char *host) { return internet_allowed(&policy,host,INTERNET_FORM); }
lwc_string *nsurl_get_component(nsurl *url,int component)
{ assert(component==NSURL_HOST);if(!url->host)return NULL;lwc_string *s=malloc(sizeof(*s));assert(s);s->data=url->host;allocations++;return s; }
const char *lwc_string_data(lwc_string *s) { return s->data; }
void lwc_string_unref(lwc_string *s) { assert(s && allocations);allocations--;free(s); }
static nserror nsurl_create(const char *text,nsurl **out)
{ *out=malloc(sizeof(**out));assert(*out);(*out)->host=text;allocations++;return NSERROR_OK; }
static void nsurl_unref(nsurl *url) { assert(url && allocations);allocations--;free(url); }
static nserror form_dom_to_data(struct form *f,struct form_control *c,struct fetch_multipart_data **out)
{ (void)f;(void)c;*out=calloc(1,sizeof(**out));assert(*out);allocations++;return NSERROR_OK; }
static void fetch_multipart_data_destroy(struct fetch_multipart_data *d) { assert(d && allocations);allocations--;free(d); }
static nserror form_url_encode(struct form *f,struct fetch_multipart_data *d,char **data)
{ (void)f;(void)d;encodings++;*data=malloc(4);assert(*data);memcpy(*data,"a=b",4);return NSERROR_OK; }
static nserror nsurl_replace_query(nsurl *url,const char *data,nsurl **out)
{ assert(!strcmp(data,"a=b"));return nsurl_create(url->host,out); }
static nserror browser_window_navigate(struct browser_window *b,nsurl *to,nsurl *from,unsigned flags,const char *data,struct fetch_multipart_data *mp,void *v)
{ (void)b;(void)from;(void)data;(void)mp;assert(to && flags==BW_NAVIGATE_HISTORY && !v);navigations++;return NSERROR_OK; }
#include "form_submit.inc"
int main(void)
{
    internet_defaults(&policy);policy.forms[0]=0;strcpy(policy.blocked,"blocked");
    for(int method=method_GET;method<=method_POST_MULTIPART;method++) {
        const struct {const char *source,*target;int allow;} cases[]={
            {"local","otherlocal",1},{"public.example","local",0},{"local","public.example",0},
            {"public.example","public.example",0},{"blocked","local",0},{"local","blocked",0},{NULL,"local",1}};
        for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
            nsurl source={cases[i].source};struct form f={cases[i].target,method};
            unsigned before=navigations,encoded=encodings;
            assert(form_submit(&source,NULL,&f,NULL)==(cases[i].allow ? NSERROR_OK : NSERROR_PERMISSION));
            assert(!allocations && navigations-before==(unsigned)cases[i].allow);
            if(!cases[i].allow)assert(encodings==encoded);
        }
    }
    puts("PASS upstream form_submit: GET, urlencoded and multipart POST; source/destination/Content policy; no denied navigation/encoding and balanced cleanup");
    return 0;
}
