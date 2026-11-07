/* PICS 1.1 rating vocabulary (Windows 98 Content Advisor).
 * Unknown services are unrated; malformed labels never grant access.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTENT_ADVISOR_H
#define CIUKI_CONTENT_ADVISOR_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
struct pics_token { const char *p;size_t n;unsigned kind; };
struct pics_parser { const char *p,*end;struct pics_token token;int bad; };
static inline void pics_next(struct pics_parser *p)
{
    while(p->p<p->end && (*p->p==' ' || *p->p=='\t' || *p->p=='\r' || *p->p=='\n'))p->p++;
    p->token=(struct pics_token){0};if(p->p==p->end)return;
    unsigned c=(unsigned char)*p->p++;
    if(c=='(' || c==')') { p->token.kind=c;return; }
    if(c=='"') {
        p->token.kind=2;p->token.p=p->p;
        while(p->p<p->end && *p->p!='"') { if(((unsigned char)*p->p<32 && *p->p!='\n' && *p->p!='\r' && *p->p!='\t') || (unsigned char)*p->p>126 || *p->p=='\\')p->bad=1;p->p++; }
        p->token.n=(size_t)(p->p-p->token.p);if(p->p==p->end)p->bad=1;else p->p++;return;
    }
    p->token.kind=1;p->token.p=p->p-1;
    while(p->p<p->end && *p->p!='(' && *p->p!=')' && *p->p!=' ' && *p->p!='\t' && *p->p!='\r' && *p->p!='\n')p->p++;
    p->token.n=(size_t)(p->p-p->token.p);
    for(size_t i=0;i<p->token.n;i++)if((unsigned char)p->token.p[i]<33 || (unsigned char)p->token.p[i]>126)p->bad=1;
}
static inline int pics_word(struct pics_parser *p,const char *s)
{
    if(p->token.kind!=1 || strlen(s)!=p->token.n)return 0;
    for(size_t i=0;i<p->token.n;i++) { unsigned c=(unsigned char)p->token.p[i];if(c>='A' && c<='Z')c+=32;if(c!=(unsigned char)s[i])return 0; }return 1;
}
static inline int pics_quote(struct pics_token t,const char *s)
{ return t.kind==2 && strlen(s)==t.n && !memcmp(t.p,s,t.n); }
static inline int pics_number(const char *s,unsigned n)
{ int v=0;for(unsigned i=0;i<n;i++) { if(s[i]<'0' || s[i]>'9')return -1;v=v*10+s[i]-'0'; }return v; }
static inline int pics_date(struct pics_token t,int64_t *stamp)
{
    if(t.kind!=2 || (t.n!=17 && t.n!=21 && t.n!=24))return 0;
    const char *p=t.p;int y=pics_number(p,4),m=pics_number(p+5,2),d=pics_number(p+8,2),h=pics_number(p+11,2),min=pics_number(p+14,2),sec=0;
    if(p[4]!='.' || p[7]!='.' || p[10]!='T' || p[13]!=':' || y<1601 || m<1 || m>12 || d<1 || h<0 || h>23 || min<0 || min>59)return 0;
    static const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if((unsigned)d>days[m-1]+(m==2 && !(y%4) && (y%100 || !(y%400))))return 0;
    unsigned at=16;if(t.n==24) { if(p[16]!=':' || (sec=pics_number(p+17,2))<0 || sec>59)return 0;at=19; }
    int zone=0;
    if(t.n==17) { if(p[16]!='Z')return 0; }
    else { int zh=pics_number(p+at+1,2),zm=pics_number(p+at+3,2);if((p[at]!='+' && p[at]!='-') || zh<0 || zh>23 || zm<0 || zm>59)return 0;zone=(zh*60+zm)*(p[at]=='-' ? -1 : 1); }
    y-=m<=2;int era=y/400,yoe=y-era*400;
    unsigned doy=(153u*(unsigned)(m+(m>2 ? -3 : 9))+2)/5+(unsigned)d-1;
    int64_t total=(int64_t)era*146097+yoe*365+yoe/4-yoe/100+doy-719468;
    *stamp=total*86400+h*3600+min*60+sec-zone*60;return 1;
}
#include "rating_service.h"
/* Labels carry service defaults followed by independently scoped labels.
 * Most-specific matching labels take precedence within each service. All
 * installed services with applicable labels must accept their categories. */
struct pics_decisions { size_t scores[PICS_SERVICES+1];int verdict[PICS_SERVICES+1]; };
struct pics_label_options { struct pics_token scope;unsigned generic,until_set,unsupported;int64_t until; };
static inline int pics_rating_services_candidates(const char *label,size_t bytes,const char *url,const unsigned limits[4],int64_t now,const struct pics_custom *custom,unsigned count,uint32_t *observed,struct pics_decisions *decisions)
{
    if(bytes>8192 || count>PICS_SERVICES)return -2;
    struct pics_parser p={.p=label,.end=label+bytes};pics_next(&p);
    if(p.token.kind!='(')return -2;pics_next(&p);if(!pics_word(&p,"pics-1.1"))return -2;pics_next(&p);
    int selected=-1,had_service=0,labels=0,group=0;unsigned option_seen=0;
    size_t *scores=decisions->scores;int *verdict=decisions->verdict;
    struct pics_label_options defaults={0},options={0};
    while(p.token.kind && !p.bad) {
        if(p.token.kind==')') { if(group) { group=0;pics_next(&p);continue; }break; }
        if(p.token.kind=='(' && labels && !group) { group=1;pics_next(&p);continue; }
        if(p.token.kind==2) {
            if(group || (had_service && !labels))return -2;selected=-1;
            if(pics_quote(p.token,"http://www.rsac.org/ratingsv01.html") || pics_quote(p.token,"http://www.rsac.org/"))selected=0;
            for(unsigned i=0;i<count;i++)if(custom[i].service && pics_quote(p.token,custom[i].service->service))selected=(int)i+1;
            had_service=1;labels=0;defaults=(struct pics_label_options){0};options=defaults;option_seen=0;pics_next(&p);continue;
        }
        if(!had_service)return -2;
        if(pics_word(&p,"l") || pics_word(&p,"labels")) { if(labels)return -2;defaults=options;labels=1;option_seen=0;pics_next(&p);continue; }
        if(pics_word(&p,"r") || pics_word(&p,"ratings")) {
            if(!labels || (options.generic && !options.scope.kind))return -2;pics_next(&p);if(p.token.kind!='(')return -2;pics_next(&p);
            uint32_t seen=0,required=15;int deny=0,any=0;
            const struct pics_service *s=selected>0?custom[selected-1].service:NULL;
            if(s) { required=s->count==32?UINT32_MAX:(1u<<s->count)-1;for(unsigned i=0;i<s->count;i++)for(unsigned j=0;j<s->count;j++) { size_t n=strlen(s->categories[i].transmit);if(!strncmp(s->categories[j].transmit,s->categories[i].transmit,n) && s->categories[j].transmit[n]=='/')required&=~(1u<<i); } }
            while(p.token.kind && p.token.kind!=')') {
                if(p.token.kind!=1)return -2;struct pics_token category=p.token;int index=-1;
                if(selected==0 && category.n==1)index=category.p[0]=='n'?0:category.p[0]=='s'?1:category.p[0]=='v'?2:category.p[0]=='l'?3:-1;
                if(s)for(unsigned i=0;i<s->count;i++)if(strlen(s->categories[i].transmit)==category.n && !memcmp(s->categories[i].transmit,category.p,category.n))index=(int)i;
                if(selected>=0 && (index<0 || (seen&(1u<<index))))return -2;
                if(index>=0)seen|=1u<<index;pics_next(&p);int multi=p.token.kind=='(';unsigned values=0;
                if(multi)pics_next(&p);
                do { if(multi && p.token.kind==')')break;float lo,hi;int ranged;
                    if(!pics_interval(&p,multi,&lo,&hi,&ranged))return -2;unsigned cardinality=1;
                    if(selected==0) {
                        if(lo<0 || hi>4 || !pics_integer_interval(&lo,&hi) || hi>limits[index])deny=1;
                        cardinality=lo==hi?1:2;
                    }
                    if(s && !pics_policy_interval(&s->categories[index],&custom[selected-1].policy.categories[index],lo,hi,&cardinality))deny=1;
                    if(!s && selected<0 && ranged && lo!=hi)cardinality=2;
                    values+=cardinality;
                }while(multi && p.token.kind && p.token.kind!=')');
                if(multi) { if(p.token.kind!=')')return -2;pics_next(&p); }
                if(selected==0 && values!=1)deny=1;
                if(s && !s->categories[index].multivalue && values!=1)deny=1;
                if(!values && index>=0)seen&=~(1u<<index);any|=values!=0;
            }
            if(p.token.kind!=')' || !any)return -2;pics_next(&p);
            size_t score=(size_t)-1;
            if(options.scope.kind) { size_t n=strlen(url);if(options.scope.n>n || memcmp(options.scope.p,url,options.scope.n) || (!options.generic && options.scope.n!=n))score=0;else if(options.generic)score=options.scope.n+1; }
            if(selected>=0 && score && !options.unsupported) {
                deny|=(seen&required)!=required || (options.until_set && (now<=0 || now>=options.until));
                if(score>scores[selected]) { scores[selected]=score;verdict[selected]=!deny; }
                else if(score==scores[selected] && deny)verdict[selected]=0;
            }
            options=defaults;option_seen=0;continue;
        }
        unsigned bit=pics_word(&p,"gen") || pics_word(&p,"generic")?1:pics_word(&p,"for")?2:pics_word(&p,"until") || pics_word(&p,"exp")?4:
            pics_word(&p,"by")?8:pics_word(&p,"on")?16:pics_word(&p,"at")?32:pics_word(&p,"full") || pics_word(&p,"complete-label")?64:
            pics_word(&p,"comment")?128:pics_word(&p,"extension")?256:0;
        if(!bit || (bit<128 && (option_seen&bit)))return -2;option_seen|=bit;pics_next(&p);
        if(bit==1) { if(pics_word(&p,"true") || pics_word(&p,"t"))options.generic=1;else if(pics_word(&p,"false") || pics_word(&p,"f"))options.generic=0;else return -2;pics_next(&p); }
        else if(bit==256) {
            if(p.token.kind!='(')return -2;pics_next(&p);if(pics_word(&p,"mandatory"))options.unsupported=1;else if(!pics_word(&p,"optional"))return -2;pics_next(&p);if(p.token.kind!=2)return -2;pics_next(&p);unsigned depth=1;
            while(p.token.kind && depth) {
                if(p.token.kind=='(') { if(++depth>16)return -2; }
                else if(p.token.kind==')')depth--;
                else if(p.token.kind!=2) { float number;if(!pics_decimal(p.token,&number))return -2; }
                pics_next(&p);
            }if(depth)return -2;
        } else { if(p.token.kind!=2)return -2;
            if(bit==2)options.scope=p.token;
            if(bit==4) { if(!pics_date(p.token,&options.until))return -2;options.until_set=1; }
            if(bit==16 || bit==32) { int64_t stamp;if(!pics_date(p.token,&stamp))return -2; }
            pics_next(&p);
        }
    }
    if(!had_service || !labels || p.bad || !pics_end(&p) || p.token.kind)return -2;
    int rated=0;for(unsigned i=0;i<=count;i++)if(scores[i]) { if(!verdict[i])return 0;*observed|=1u<<i;rated=1; }return rated?1:-1;
}
static inline int pics_rating_services_observed(const char *label,size_t bytes,const char *url,const unsigned limits[4],int64_t now,const struct pics_custom *custom,unsigned count,uint32_t *observed)
{
    struct pics_decisions decisions={0};int result=pics_rating_services_candidates(label,bytes,url,limits,now,custom,count,observed,&decisions);
    return result==-2?0:result;
}
static inline int pics_rating_services(const char *label,size_t bytes,const char *url,const unsigned limits[4],int64_t now,const struct pics_custom *custom,unsigned count)
{
    if(count>PICS_SERVICES)return 0;uint32_t observed=0;int result=pics_rating_services_observed(label,bytes,url,limits,now,custom,count,&observed);
    uint32_t required=((1u<<count)-1)<<1;
    return result>0 && required && (observed&required)!=required?-1:result;
}
static inline int pics_rating(const char *label,size_t bytes,const char *url,const unsigned limits[4],int64_t now)
{ return pics_rating_services(label,bytes,url,limits,now,NULL,0); }
#endif
