/* RSACi/PICS 1.1 default rating vocabulary (Windows 98 Content Advisor).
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
        while(p->p<p->end && *p->p!='"') { if((unsigned char)*p->p<32 || (unsigned char)*p->p>126 || *p->p=='\\')p->bad=1;p->p++; }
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
/* -1: no applicable supported rating; 0: denied/malformed; 1: allowed.
 * Every applicable label must meet all four limits. Labels cannot rate
 * another document unless the explicit `for`/`generic` scope matches. */
static inline int pics_rating(const char *label,size_t bytes,const char *url,const unsigned limits[4],int64_t now)
{
    if(bytes>8192)return 0;
    struct pics_parser p={.p=label,.end=label+bytes};pics_next(&p);
    if(p.token.kind!='(')return 0;pics_next(&p);if(!pics_word(&p,"pics-1.1"))return 0;pics_next(&p);
    int supported=0,rated=0,had_service=0,generic=0,scope=1,until_set=0;int64_t until=0;
    while(p.token.kind && p.token.kind!=')' && !p.bad) {
        if(p.token.kind==2) {
            supported=pics_quote(p.token,"http://www.rsac.org/ratingsv01.html");had_service=1;
            generic=0;scope=1;until_set=0;pics_next(&p);continue;
        }
        if(!had_service)return 0;
        if(pics_word(&p,"l") || pics_word(&p,"labels")) { pics_next(&p);continue; }
        if(pics_word(&p,"gen") || pics_word(&p,"generic")) {
            pics_next(&p);if(pics_word(&p,"true"))generic=1;else if(pics_word(&p,"false"))generic=0;else return 0;
            pics_next(&p);continue;
        }
        if(pics_word(&p,"for")) {
            pics_next(&p);if(p.token.kind!=2)return 0;
            size_t n=strlen(url);scope=p.token.n<=n && !memcmp(p.token.p,url,p.token.n) && (generic || p.token.n==n);
            pics_next(&p);continue;
        }
        if(pics_word(&p,"until") || pics_word(&p,"exp")) {
            pics_next(&p);if(!pics_date(p.token,&until))return 0;until_set=1;pics_next(&p);continue;
        }
        if(pics_word(&p,"by") || pics_word(&p,"on") || pics_word(&p,"comment") || pics_word(&p,"full")) {
            pics_next(&p);if(p.token.kind!=2)return 0;pics_next(&p);continue;
        }
        if(pics_word(&p,"r") || pics_word(&p,"ratings")) {
            pics_next(&p);if(p.token.kind!='(')return 0;pics_next(&p);
            unsigned seen=0,bad=0;
            while(p.token.kind && p.token.kind!=')') {
                int index=p.token.kind==1 && p.token.n==1 ? p.token.p[0]=='n' ? 0 : p.token.p[0]=='s' ? 1 : p.token.p[0]=='v' ? 2 : p.token.p[0]=='l' ? 3 : -1 : -1;
                pics_next(&p);
                if(p.token.kind!=1 || p.token.n!=1 || p.token.p[0]<'0' || p.token.p[0]>'4')return 0;
                if(index<0) { if(supported)return 0; }
                else { if(seen&(1u<<index))return 0;seen|=1u<<index;bad|=(unsigned)(p.token.p[0]-'0')>limits[index]; }
                pics_next(&p);
            }
            if(p.token.kind!=')')return 0;pics_next(&p);
            if(supported && scope) {
                if(seen!=15 || bad || (until_set && (now<=0 || now>=until)))return 0;rated=1;
            }
            continue;
        }
        return 0;
    }
    if(p.bad || p.token.kind!=')')return 0;pics_next(&p);if(p.token.kind)return 0;
    return rated ? 1 : -1;
}
#endif
