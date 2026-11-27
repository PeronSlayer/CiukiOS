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
    /* fx-bc-nw5: the remaining IE 5 Internet Options (docs/validation/fx-bc-nw5.md).
     * General > Languages: ordered language tags, comma separated. */
    char languages[96];
    /* Security > Custom Level > User Authentication, per zone: 1 prompts for
     * a user name and password, 0 is Anonymous logon. */
    unsigned logon[4];
    /* General > Colors: Windows colors or these text/background colors,
     * link colors and the optional hover color, as 0xRRGGBB. */
    unsigned windows_colors,text_color,background_color,link_color,visited_color,hover_color,use_hover;
    /* General > Accessibility, and "Format documents using my style sheet". */
    unsigned ignore_colors,ignore_font_styles,ignore_font_sizes;
    char user_css[256];
    /* General > Fonts: proportional font (0 sans-serif, 1 serif) and the
     * View > Text Size step, 0 Smallest .. 2 Medium .. 4 Largest. */
    unsigned font_family,font_size;
    /* Connections > LAN Settings > Advanced: Secure (HTTPS) proxy when not
     * the same for all protocols, and the Exceptions list. */
    char secure_proxy[254];
    unsigned secure_port,same_proxy;
    char proxy_exceptions[254];
    /* Advanced tab: Multimedia, Browsing, Printing and Search settings. */
    unsigned show_pictures,play_animations,print_backgrounds,underline_links,address_search;
    char pac_url[512],dial_entry[48],cache_folder[256];
    unsigned auto_dial,work_offline,cache_check;
};
/* IE 5 Advanced > Browsing > Underline links. */
enum { INTERNET_UNDERLINE_ALWAYS, INTERNET_UNDERLINE_NEVER, INTERNET_UNDERLINE_HOVER };
enum { INTERNET_CACHE_EVERY_VISIT,INTERNET_CACHE_ON_START,INTERNET_CACHE_AUTOMATIC,INTERNET_CACHE_NEVER };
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
    o->cache_check=INTERNET_CACHE_AUTOMATIC;
    for(unsigned i=0;i<3;i++)o->scripts[i]=o->cookies[i]=o->forms[i]=o->downloads[i]=1;
    /* IE 5 defaults: prompt for logons, Windows colors, blue/purple links,
     * red hover color off, Medium text, pictures and animations on, links
     * always underlined, Address bar search on. */
    for(unsigned i=0;i<4;i++)o->logon[i]=1;
    o->windows_colors=1;o->text_color=0x000000;o->background_color=0xffffff;
    o->link_color=0x0000ff;o->visited_color=0x800080;o->hover_color=0xff0000;
    o->font_size=2;o->same_proxy=1;o->show_pictures=1;o->play_animations=1;o->address_search=1;
    /* IE 5 prints no backgrounds by default; CiukiOS keeps printing them, the
     * behaviour fx-netsurf2's print path established (lane decision). */
    o->print_backgrounds=1;
}
/* Security level presets of the Security tab (IE 5: High, Medium,
 * Medium-low, Low) applied to one zone's settings. */
enum { INTERNET_LEVEL_HIGH, INTERNET_LEVEL_MEDIUM, INTERNET_LEVEL_MEDIUM_LOW, INTERNET_LEVEL_LOW };
static inline void internet_zone_level(struct cp_internet_options *o,unsigned zone,unsigned level)
{
    if(zone>3)return;
    unsigned high=level==INTERNET_LEVEL_HIGH;
    o->scripts[zone]=!high;o->cookies[zone]=!high;o->downloads[zone]=!high;o->forms[zone]=1;o->logon[zone]=1;
}
static inline int internet_logon_allowed(const struct cp_internet_options *o,const char *host)
{ return o && !o->policy_error && o->logon[internet_zone(o,host?host:"")]!=0; }
static inline int internet_language_valid(const char *s)
{
    /* RFC 5646 primary/sub tags: letters, digits and '-', comma separated. */
    unsigned tags=0,length=0;
    for(const char *p=s;;p++) {
        unsigned c=(unsigned char)*p;
        if(!c || c==',') { if(!length && *s)return 0;if(length)tags++;length=0;if(!c)break;continue; }
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-') || ++length>35)return 0;
    }
    return tags<=8;
}
/* Accept-Language as IE 5 sends it: the first language without q, then
 * decreasing q-values ("it-IT,en-US;q=0.5"). -1 when no language is set. */
static inline int internet_accept_language(const struct cp_internet_options *o,char *out,size_t cap)
{
    if(!o || !o->languages[0] || !internet_language_valid(o->languages) || cap<2)return -1;
    unsigned count=1;for(const char *p=o->languages;*p;p++)if(*p==',')count++;
    size_t at=0;unsigned index=0;out[0]=0;
    for(const char *p=o->languages;*p;) {
        const char *end=strchr(p,',');if(!end)end=p+strlen(p);
        size_t n=(size_t)(end-p);
        unsigned q=(20*(count-index)+count)/(2*count); /* tenths: (count-index)/count rounded */
        if(at+n+8>=cap)return -1;
        if(index)out[at++]=',';
        memcpy(out+at,p,n);at+=n;
        if(index) { out[at++]=';';out[at++]='q';out[at++]='=';out[at++]='0';out[at++]='.';out[at++]=(char)('0'+(q>9?9:q?q:1)); }
        out[at]=0;index++;p=*end?end+1:end;
    }
    return 0;
}
/* IE proxy Exceptions: entries separated by ';' (or spaces/commas), '*'
 * wildcards ("*.example.com", "192.168.*"), and "<local>" for host names
 * without a dot (the "Bypass proxy server for local addresses" box). */
static inline int internet_wild(const char *p,size_t pn,const char *h)
{
    if(!pn)return !*h;
    if(*p=='*') { for(const char *x=h;;x++) { if(internet_wild(p+1,pn-1,x))return 1;if(!*x)return 0; } }
    unsigned a=(unsigned char)*p,b=(unsigned char)*h;if(!b)return 0;
    if(a>='A'&&a<='Z')a+=32;if(b>='A'&&b<='Z')b+=32;
    return a==b && internet_wild(p+1,pn-1,h+1);
}
static inline int internet_proxy_exception(const struct cp_internet_options *o,const char *host)
{
    for(const char *p=o->proxy_exceptions;*p;) {
        while(*p==';' || *p==' ' || *p==',')p++;
        const char *end=p;while(*end && *end!=';' && *end!=' ' && *end!=',')end++;
        size_t n=(size_t)(end-p);
        if(n==7 && !strncmp(p,"<local>",7)) { if(*host && !strchr(host,'.'))return 1; }
        else if(n && internet_wild(p,n,host))return 1;
        p=end;
    }
    return 0;
}
static inline int internet_exceptions_valid(const char *s)
{
    for(const char *p=s;*p;p++) {
        unsigned c=(unsigned char)*p;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||strchr("-.*;,<> ",(int)c)))return 0;
    }
    return 1;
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
    if(o->cache_check>INTERNET_CACHE_NEVER || !memchr(o->cache_folder,0,sizeof(o->cache_folder)))return 0;
    if(o->cache_folder[0] && (o->cache_folder[0]!='/' || o->cache_folder[1]=='/' || strstr(o->cache_folder,"/..")))return 0;
    for(const unsigned char *p=(const void *)o->cache_folder;*p;p++)if(*p<32 || *p==127)return 0;
    if(!memchr(o->pac_url,0,sizeof(o->pac_url)) || !memchr(o->dial_entry,0,sizeof(o->dial_entry)) || o->auto_dial>1 || o->work_offline>1)return 0;
    if(o->pac_url[0]) {
        const char *p=o->pac_url;
        if(!strncmp(p,"http://",7))p+=7;else if(!strncmp(p,"https://",8))p+=8;else return 0;
        if(!*p || *p=='/' || memchr(p,'@',strcspn(p,"/?#")))return 0;
        for(;*p;p++)if((unsigned char)*p<=32 || (unsigned char)*p==127)return 0;
    }
    for(const unsigned char *p=(const void *)o->dial_entry;*p;p++)if(*p<32 || *p==127)return 0;
    if(o->auto_dial && !o->dial_entry[0])return 0;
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
    for(unsigned i=0;i<4;i++)if(o->scripts[i]>1 || o->cookies[i]>1 || o->forms[i]>1 || o->downloads[i]>1 || o->logon[i]>1)return 0;
    if(!memchr(o->languages,0,sizeof(o->languages)) || !internet_language_valid(o->languages) ||
       !memchr(o->user_css,0,sizeof(o->user_css)) || !memchr(o->secure_proxy,0,sizeof(o->secure_proxy)) ||
       !memchr(o->proxy_exceptions,0,sizeof(o->proxy_exceptions)) || !internet_exceptions_valid(o->proxy_exceptions))return 0;
    if(o->windows_colors>1 || o->use_hover>1 || o->ignore_colors>1 || o->ignore_font_styles>1 || o->ignore_font_sizes>1 ||
       o->font_family>1 || o->font_size>4 || o->same_proxy>1 || o->secure_port>65535 || o->show_pictures>1 ||
       o->play_animations>1 || o->print_backgrounds>1 || o->underline_links>2 || o->address_search>1)return 0;
    unsigned colors[]={o->text_color,o->background_color,o->link_color,o->visited_color,o->hover_color};
    for(unsigned i=0;i<5;i++)if(colors[i]>0xffffff)return 0;
    if(o->user_css[0] && (o->user_css[0]!='/' || strstr(o->user_css,"/..")))return 0;
    for(const unsigned char *p=(const void *)o->user_css;*p;p++)if(*p<32 || *p==127)return 0;
    for(const unsigned char *p=(const void *)o->secure_proxy;*p;p++)
        if(!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') || *p=='-' || *p=='.'))return 0;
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
