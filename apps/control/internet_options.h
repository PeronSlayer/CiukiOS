/* Shared Internet page/browser preferences, private source API.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTERNET_OPTIONS_H
#define CIUKI_INTERNET_OPTIONS_H
#include <string.h>
#include "content_advisor.h"
#define INTERNET_OPTIONS_PATH "/system/settings/internet.cfg"
#define INTERNET_SEARCH_DEFAULT "https://lite.duckduckgo.com/lite/"
struct cp_internet_options {
    char home[512],proxy[254];
    char search[512];
    unsigned port,cache_mb,history_days;
    char proxy_user[96],proxy_password[96],trusted[254],restricted[254];
    unsigned bypass_local,scripts[4];
    unsigned cookies[4],forms[4],downloads[4];
    char blocked[254];
    char approved[254];
    unsigned advisor,unrated,ratings[4]; /* RSACi: nudity, sex, violence, language */
    char rating_paths[PICS_SERVICES][256];
    char rating_settings[PICS_SERVICES][PICS_POLICY_TEXT];
    unsigned policy_error; /* runtime-only: unreadable policy denies actions */
};
static inline int internet_sites_valid(const char *s)
{
    for(unsigned i=0;s[i];i++) {
        unsigned c=(unsigned char)s[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-' || c=='.' || c==';'))return 0;
    }
    return 1;
}
static inline int internet_site_match(const char *list,const char *host)
{
    size_t hn=strlen(host);if(hn && host[hn-1]=='.')hn--;
    for(const char *p=list;*p;) {
        const char *end=strchr(p,';');if(!end)end=p+strlen(p);
        size_t n=(size_t)(end-p);if(n && p[n-1]=='.')n--;
        if(n && n==hn) {
            size_t i=0;
            for(;i<n;i++) {
                unsigned a=(unsigned char)p[i],b=(unsigned char)host[i];
                if(a>='A' && a<='Z')a+=32;if(b>='A' && b<='Z')b+=32;
                if(a!=b)break;
            }
            if(i==n)return 1;
        }
        p=*end ? end+1 : end;
    }
    return 0;
}
/* Internet=0, local intranet=1, trusted=2, restricted=3. */
static inline unsigned internet_zone(const struct cp_internet_options *o,const char *host)
{
    if(internet_site_match(o->restricted,host))return 3;
    if(internet_site_match(o->trusted,host))return 2;
    if(!*host)return 0;
    unsigned parts[4]={0},part=0,digits=0;int numeric=1;
    for(const char *p=host;;p++) {
        unsigned c=(unsigned char)*p;
        if(c>='0' && c<='9') { if(++digits>3 || (parts[part]=parts[part]*10+c-'0')>255) { numeric=0;break; } }
        else if(c=='.' && digits && part<3) { part++;digits=0; }
        else { if(c || part!=3 || !digits)numeric=0;break; }
    }
    if(numeric)return parts[0]==127 || parts[0]==10 || (parts[0]==192 && parts[1]==168) ||
                      (parts[0]==172 && parts[1]>=16 && parts[1]<=31)?1:0;
    /* A dotless DNS name is intranet. Malformed addresses and IPv6 literals
     * never inherit that rule; IPv6 transport is not implemented here. */
    int hostname=0;
    for(const char *p=host;*p;p++) {
        unsigned c=(unsigned char)*p;
        if((c>='a' && c<='z') || (c>='A' && c<='Z'))hostname=1;
        else if(!((c>='0' && c<='9') || c=='-'))return 0;
    }
    if(hostname)return 1;
    return 0;
}
enum internet_action { INTERNET_SCRIPT, INTERNET_COOKIE, INTERNET_FORM, INTERNET_DOWNLOAD, INTERNET_CONTENT };
static inline int internet_allowed(const struct cp_internet_options *o,const char *host,enum internet_action action)
{
    if (!o || !host || o->policy_error || internet_site_match(o->blocked,host)) return 0;
    unsigned zone=internet_zone(o,host);
    switch (action) {
    case INTERNET_SCRIPT: return o->scripts[zone]!=0;
    case INTERNET_COOKIE: return o->cookies[zone]!=0;
    case INTERNET_FORM: return o->forms[zone]!=0;
    case INTERNET_DOWNLOAD: return o->downloads[zone]!=0;
    case INTERNET_CONTENT: return 1;
    }
    return 0;
}
static inline void internet_defaults(struct cp_internet_options *o)
{
    /* Initialize in place: custom rating policies make this record larger
     * than a native process's small automatic-workspace allowance. */
    memset(o,0,sizeof(*o));strcpy(o->home,"about:welcome");strcpy(o->search,INTERNET_SEARCH_DEFAULT);
    o->port=8080;o->cache_mb=2;o->history_days=20;
    for(unsigned i=0;i<3;i++)o->scripts[i]=o->cookies[i]=o->forms[i]=o->downloads[i]=1;
}
static inline int internet_search_valid(const char *url,size_t capacity)
{
    if(!memchr(url,0,capacity))return 0;
    unsigned prefix=!strncmp(url,"https://",8)?8:!strncmp(url,"http://",7)?7:0;
    if(!prefix || !url[prefix] || url[prefix]=='/' || url[prefix]=='?' || url[prefix]=='#' || url[prefix]==':')return 0;
    for(const unsigned char *p=(const void *)url;*p;p++)if(*p<=32 || *p==127 || *p=='\\')return 0;
    return 1;
}
static inline int internet_valid(const struct cp_internet_options *o)
{
    if(o->policy_error)return 0;
    if(!internet_search_valid(o->search,sizeof(o->search)))return 0;
    if(!memchr(o->proxy_user,0,sizeof(o->proxy_user)) || !memchr(o->proxy_password,0,sizeof(o->proxy_password)) ||
        !memchr(o->trusted,0,sizeof(o->trusted)) || !memchr(o->restricted,0,sizeof(o->restricted)) ||
        o->history_days>999 || o->bypass_local>1 || !internet_sites_valid(o->trusted) || !internet_sites_valid(o->restricted))return 0;
    if (!memchr(o->blocked,0,sizeof(o->blocked)) || !internet_sites_valid(o->blocked) ||
        !memchr(o->approved,0,sizeof(o->approved)) || !internet_sites_valid(o->approved) || o->advisor>1 || o->unrated>1) return 0;
    for(unsigned i=0;i<4;i++)if(o->ratings[i]>4)return 0;
    for(unsigned i=0;i<PICS_SERVICES;i++) {
        if(!memchr(o->rating_paths[i],0,sizeof(o->rating_paths[i])) || !memchr(o->rating_settings[i],0,sizeof(o->rating_settings[i])))return 0;
        const char *path=o->rating_paths[i],*settings=o->rating_settings[i];
        if(!path[0]) { if(settings[0])return 0;continue; }
        const char *prefix=PICS_SERVICE_DIRECTORY "/ContentAdvisor-";size_t n=strlen(prefix);
        if(strncmp(path,prefix,n) || strlen(path)!=n+68 || strcmp(path+n+64,".rat"))return 0;
        for(unsigned j=0;j<64;j++)if(!strchr("0123456789abcdef",path[n+j]))return 0;
        if(!*settings || strlen(settings)%24)return 0;
        for(unsigned j=0;settings[j];j++)if(!strchr("0123456789abcdef",settings[j]))return 0;
        for(unsigned j=0;j<i;j++)if(!strcmp(o->rating_paths[j],path))return 0;
    }
    for(unsigned i=0;i<4;i++)if(o->scripts[i]>1 || o->cookies[i]>1 || o->forms[i]>1 || o->downloads[i]>1)return 0;
    for(const unsigned char *p=(const void *)o->proxy_user;*p;p++)if(*p<32 || *p>126 || *p==':')return 0;
    for(const unsigned char *p=(const void *)o->proxy_password;*p;p++)if(*p<32 || *p>126)return 0;
    if(!o->home[0] || !memchr(o->home,0,sizeof(o->home)) || !memchr(o->proxy,0,sizeof(o->proxy)) || !o->port || o->port>65535 || o->cache_mb>16)return 0;
    if(strncmp(o->home,"http://",7) && strncmp(o->home,"https://",8) && strncmp(o->home,"about:",6) && strncmp(o->home,"file:///",8))return 0;
    for(const unsigned char *p=(const void *)o->home;*p;p++)if(*p<=32 || *p==127)return 0;
    for(const unsigned char *p=(const void *)o->proxy;*p;p++)
        if(!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') || *p=='-' || *p=='.'))return 0;
    return 1;
}
#endif
