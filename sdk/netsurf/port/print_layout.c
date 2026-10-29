/* A separate DOM snapshot, selected and laid out for print media.
 * Never enters upstream's unimplemented/asserting HTML clone path.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <dom/dom.h>
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "netsurf/content.h"
#include "content/hlcache.h"
#include "html/private.h"
#include "docmem.h"
#include "budget.h"
#include "print_layout.h"
extern int schedule_run(void);
extern void ciuki_fetch_pump(void);
static struct {
    nsurl *url,*base;
    unsigned width,height;
    bool ready,failed,busy;
} job;
void ciuki_print_html_setup(struct html_content *html)
{
    if(!job.url || !nsurl_compare(content_get_url(&html->base),job.url,NSURL_COMPLETE))return;
    nsurl_unref(html->base_url);html->base_url=nsurl_ref(job.base);
    html->media.type=CSS_MEDIA_PRINT;
    html->media.width=job.width;html->media.height=job.height;
    html->enable_scripting=false;
}
struct snapshot { char *data;size_t used,capacity,limit; };
static int add(struct snapshot *s,const char *text,size_t n)
{
    if(n>s->limit-s->used)return -1;
    if(s->used+n+1>s->capacity) {
        size_t cap=s->capacity?s->capacity:4096;
        while(cap<s->used+n+1)cap*=2;
        if(cap>s->limit+1)cap=s->limit+1;
        char *p=realloc(s->data,cap);if(!p)return -1;s->data=p;s->capacity=cap;
    }
    memcpy(s->data+s->used,text,n);s->used+=n;s->data[s->used]=0;return 0;
}
static int literal(struct snapshot *s,const char *text) { return add(s,text,strlen(text)); }
static int escaped(struct snapshot *s,dom_string *text,bool raw)
{
    if(!text)return 0;
    const char *p=dom_string_data(text);size_t n=dom_string_byte_length(text);
    for(size_t i=0;i<n;i++) {
        const char *e=raw?NULL:p[i]=='&'?"&amp;":p[i]=='<'?"&lt;":p[i]=='"'?"&quot;":NULL;
        if(e?literal(s,e):add(s,p+i,1))return -1;
    }
    return 0;
}
static int node_snapshot(struct snapshot *s,dom_node *node,unsigned depth,bool raw)
{
    if(depth>CIUKI_DOM_DEPTH)return -1;
    dom_node_type type;dom_string *name=NULL,*value=NULL;dom_namednodemap *attrs=NULL;
    dom_node *child=NULL;int error=-1;
    if(dom_node_get_node_type(node,&type)!=DOM_NO_ERR)return -1;
    if(type==DOM_TEXT_NODE || type==DOM_CDATA_SECTION_NODE) {
        if(dom_node_get_node_value(node,&value)!=DOM_NO_ERR)return -1;
        error=escaped(s,value,raw);dom_string_unref(value);return error;
    }
    if(type==DOM_ELEMENT_NODE) {
        if(dom_node_get_node_name(node,&name)!=DOM_NO_ERR || !name)goto done;
        /* A print snapshot cannot execute scripts or load new browsing contexts. */
        if(!strcasecmp(dom_string_data(name),"script")) { error=0;goto done; }
        raw=!strcasecmp(dom_string_data(name),"style");
        if(literal(s,"<") || add(s,dom_string_data(name),dom_string_byte_length(name)))goto done;
        if(dom_node_get_attributes(node,&attrs)!=DOM_NO_ERR)goto done;
        uint32_t count=0;
        if(attrs && dom_namednodemap_get_length(attrs,&count)!=DOM_NO_ERR)goto done;
        for(uint32_t i=0;i<count;i++) {
            dom_node *attr=NULL;dom_string *key=NULL,*val=NULL;
            if(dom_namednodemap_item(attrs,i,&attr)!=DOM_NO_ERR || !attr)goto done;
            int bad=dom_node_get_node_name(attr,&key)!=DOM_NO_ERR || dom_node_get_node_value(attr,&val)!=DOM_NO_ERR;
            if(!bad)bad=literal(s," ") || escaped(s,key,true) || literal(s,"=\"") || escaped(s,val,false) || literal(s,"\"");
            dom_string_unref(key);dom_string_unref(val);dom_node_unref(attr);
            if(bad)goto done;
        }
        if(literal(s,">"))goto done;
    }
    if(dom_node_get_first_child(node,&child)!=DOM_NO_ERR)goto done;
    while(child) {
        dom_node *next=NULL;
        if(node_snapshot(s,child,depth+1,raw) || dom_node_get_next_sibling(child,&next)!=DOM_NO_ERR)goto done;
        dom_node_unref(child);child=next;
    }
    if(type==DOM_ELEMENT_NODE) {
        const char *voids[]={"area","base","br","col","embed","hr","img","input","link","meta","param","source","track","wbr"};
        bool is_void=false;
        for(unsigned i=0;i<sizeof(voids)/sizeof(*voids);i++)if(!strcasecmp(dom_string_data(name),voids[i]))is_void=true;
        if(!is_void && (literal(s,"</") || escaped(s,name,true) || literal(s,">")))goto done;
    }
    error=0;
done:
    dom_node_unref(child);dom_namednodemap_unref(attrs);dom_string_unref(name);return error;
}
static nserror print_event(struct hlcache_handle *h,const hlcache_event *event,void *unused)
{
    (void)unused;
    if(event->type==CONTENT_MSG_GETDIMS) {
        *event->data.getdims.viewport_width=job.width;*event->data.getdims.viewport_height=job.height;
    } else if(event->type==CONTENT_MSG_READY)content_reformat(h,false,(int)job.width,(int)job.height);
    else if(event->type==CONTENT_MSG_DONE)job.ready=true;
    else if(event->type==CONTENT_MSG_ERROR)job.failed=true;
    return NSERROR_OK;
}
struct hlcache_handle *ciuki_print_layout(struct hlcache_handle *source,unsigned width,unsigned height)
{
    if(job.busy) { errno=EBUSY;return NULL; }
    if(content_get_type(source)!=CONTENT_HTML)return NULL;
    job.busy=true;
    html_content *html=(html_content *)hlcache_handle_get_content(source);
    struct snapshot s={.limit=ciuki_doc_budget()/4};
    struct hlcache_handle *result=NULL;char *encoded=NULL;
    if(!html->document || literal(&s,"<!doctype html>") || node_snapshot(&s,(dom_node *)html->document,0,false))goto done;
    const char *prefix="data:text/html;charset=utf-8,";size_t prefix_len=strlen(prefix);
    encoded=malloc(prefix_len+3*s.used+1);if(!encoded)goto done;
    memcpy(encoded,prefix,prefix_len);
    static const char hex[]="0123456789abcdef";
    for(size_t i=0;i<s.used;i++) {
        unsigned c=(unsigned char)s.data[i];encoded[prefix_len+3*i]='%';
        encoded[prefix_len+3*i+1]=hex[c>>4];encoded[prefix_len+3*i+2]=hex[c&15];
    }
    encoded[prefix_len+3*s.used]=0;
    if(nsurl_create(encoded,&job.url)!=NSERROR_OK)goto done;
    job.base=nsurl_ref(html->base_url);job.width=width;job.height=height;job.ready=job.failed=false;
    if(hlcache_handle_retrieve(job.url,0,NULL,NULL,print_event,NULL,NULL,CONTENT_HTML,&result)!=NSERROR_OK)goto done;
    struct timespec start,now;clock_gettime(CLOCK_MONOTONIC,&start);
    while(!job.ready && !job.failed) {
        ciuki_fetch_pump();(void)schedule_run();ciuki_ui_keepalive();
        clock_gettime(CLOCK_MONOTONIC,&now);
        if(now.tv_sec-start.tv_sec>=30) { job.failed=true;break; }
        struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    if(job.failed || !job.ready) { hlcache_handle_abort(result);hlcache_handle_release(result);result=NULL; }
done:
    free(encoded);free(s.data);
    if(job.url)nsurl_unref(job.url);if(job.base)nsurl_unref(job.base);
    job.url=job.base=NULL;job.busy=false;
    if(!result)errno=EIO;
    return result;
}
