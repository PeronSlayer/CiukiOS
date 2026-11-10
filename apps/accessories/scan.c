/* Native eSCL scanner data source: source selection, capability negotiation,
 * scan job creation, device image transfer and job cancellation. This is an
 * acquisition transport, not a TWAIN DLL loader or a file-open substitute.
 * SPDX-License-Identifier: MIT */
#include "scan.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#ifndef EPROTO
#define EPROTO EINVAL
#endif
#define SCAN_LIMIT (32u*1024u*1024u)
#define HEADER_LIMIT 16384u
static int checkpoint(const struct scan_io *io)
{ return io->checkpoint ? io->checkpoint(io->ctx) : 0; }
static int safe_path(const char *s)
{
    if(s[0]!='/' || s[1]=='/')return 0;
    for(;*s;s++)if((unsigned char)*s<=32 || (unsigned char)*s>=127 || *s=='#' || *s=='\\')return 0;
    return 1;
}
static int endpoint(struct scan_source *s,const char *url)
{
    if(strncmp(url,"http://",7))return -EINVAL;
    const char *p=url+7,*end=strchr(p,'/');if(!end)end=p+strlen(p);
    const char *colon=memchr(p,':',(size_t)(end-p));size_t host=(size_t)((colon?colon:end)-p);
    if(!host || host>=sizeof(s->host))return -EINVAL;
    for(size_t i=0;i<host;i++)if(!isalnum((unsigned char)p[i]) && p[i]!='.' && p[i]!='-')return -EINVAL;
    memcpy(s->host,p,host);s->host[host]=0;s->port=80;
    if(colon) {
        unsigned port=0;if(colon+1==end)return -EINVAL;
        for(p=colon+1;p<end;p++) { if(*p<'0'||*p>'9'||port>6553)return -EINVAL;port=port*10+(unsigned)(*p-'0'); }
        if(!port||port>65535)return -EINVAL;s->port=port;
    }
    const char *base=*end?end:"/eSCL";size_t n=strlen(base);while(n>1&&base[n-1]=='/')n--;
    if(n>=sizeof(s->base) || !safe_path(base) || strchr(base,'?'))return -EINVAL;
    memcpy(s->base,base,n);s->base[n]=0;return 0;
}
static int decimal(const char *p,size_t *out)
{
    size_t n=0;if(!*p)return 0;
    for(;*p;p++) { if(*p<'0'||*p>'9'||n>(SIZE_MAX-9)/10)return 0;n=n*10+(unsigned)(*p-'0'); }
    *out=n;return 1;
}
struct response { unsigned status;char location[512];uint8_t *body;size_t size; };
static int request(const struct scan_source *s,const struct scan_io *io,const char *method,
                   const char *path,const char *body,size_t limit,struct response *out,int cleanup)
{
    memset(out,0,sizeof(*out));if(!safe_path(path))return -EINVAL;
    int e=cleanup?0:checkpoint(io);if(e)return e;
    e=io->open(io->ctx,s->host,s->port,cleanup);if(e)return e;
    char head[1536];size_t body_n=body?strlen(body):0;
    int h=snprintf(head,sizeof(head),"%s %s HTTP/1.0\r\nHost: %s:%u\r\nConnection: close\r\nAccept: */*\r\nContent-Type: text/xml\r\nContent-Length: %zu\r\n\r\n",method,path,s->host,s->port,body_n); /* l10n-ignore: HTTP request */
    if(h<0 || (size_t)h>=sizeof(head))e=-EFBIG;
    for(unsigned part=0;part<2&&!e;part++) {
        const char *data=part?body:head;size_t n=part?body_n:(size_t)h,at=0;
        while(at<n&&!e) {
            if(!cleanup&&(e=checkpoint(io)))break;
            ssize_t sent=io->write(io->ctx,data+at,n-at);
            if(sent<=0 || (size_t)sent>n-at)e=sent<0?(int)sent:-EIO;else at+=(size_t)sent;
        }
    }
    char *headers=malloc(HEADER_LIMIT+1);size_t used=0,want=0;int length=0,finished=0;
    if(!headers)e=-ENOMEM;
    while(!e&&!finished) {
        if(!cleanup&&(e=checkpoint(io)))break;
        ssize_t got=io->read(io->ctx,headers+used,1);
        if(got!=1) { e=got<0?(int)got:-EIO;break; }
        if(!headers[used] || (unsigned char)headers[used]==127) { e=-EPROTO;break; }
        used++;headers[used]=0;
        if(used>=4&&!memcmp(headers+used-4,"\r\n\r\n",4))finished=1;
        else if(used==HEADER_LIMIT)e=-EFBIG;
    }
    if(!e) {
        if(strncmp(headers,"HTTP/1.0 ",9)&&strncmp(headers,"HTTP/1.1 ",9))e=-EPROTO;
        else if(used<14||headers[12]!=' '||headers[9]<'1'||headers[9]>'5'||!isdigit((unsigned char)headers[10])||!isdigit((unsigned char)headers[11]))e=-EPROTO;
        else out->status=(unsigned)(headers[9]-'0')*100+(unsigned)(headers[10]-'0')*10+(unsigned)(headers[11]-'0');
        char *line=strstr(headers,"\r\n");if(line)line+=2;
        while(!e&&line&&*line!='\r') {
            char *end=strstr(line,"\r\n"),*colon=strchr(line,':');
            if(!end||!colon||colon>end||line==colon) { e=-EPROTO;break; }
            *end=0;*colon=0;char *value=colon+1;while(*value==' '||*value=='\t')value++;
            char *tail=end;while(tail>value&&(tail[-1]==' '||tail[-1]=='\t'))*--tail=0;
            if(!strcasecmp(line,"Content-Length")) {
                if(length || !decimal(value,&want) || want>limit)e=-EFBIG;else length=1;
            } else if(!strcasecmp(line,"Transfer-Encoding") || (!strcasecmp(line,"Content-Encoding")&&strcasecmp(value,"identity")))e=-ENOTSUP;
            else if(!strcasecmp(line,"Location")) {
                if(out->location[0]||strlen(value)>=sizeof(out->location))e=-EPROTO;
                else strcpy(out->location,value);
            }
            line=end+2;
        }
    }
    size_t cap=length?want:4096;if(cap>limit)cap=limit;
    if(!e) { out->body=malloc(cap+1);if(!out->body)e=-ENOMEM; }
    while(!e && (!length||out->size<want)) {
        if(!cleanup&&(e=checkpoint(io)))break;
        if(out->size==cap) {
            if(cap==limit) { uint8_t extra;ssize_t got=io->read(io->ctx,&extra,1);if(got)e=got<0?(int)got:-EFBIG;break; }
            size_t grow=cap>limit/2?limit:cap*2;uint8_t *p=realloc(out->body,grow+1);
            if(!p) { e=-ENOMEM;break; }out->body=p;cap=grow;
        }
        ssize_t got=io->read(io->ctx,out->body+out->size,cap-out->size);
        if(got<0 || (size_t)got>cap-out->size) { e=got<0?(int)got:-EIO;break; }
        if(!got) { if(length&&out->size!=want)e=-EIO;break; }out->size+=(size_t)got;
    }
    free(headers);io->close(io->ctx);
    if(e) { free(out->body);out->body=NULL;out->size=0; }
    else out->body[out->size]=0;
    return e;
}
/* Recognize bounded XML leaves by local name, independent of namespace prefix.
 * DTD/entity expansion is deliberately unavailable. The source capability
 * block is isolated before selecting its first compatible setting profile. */
static char *leaf(char *xml,const char *name,char **after)
{
    for(char *p=xml;(p=strchr(p,'<'))!=NULL;p++) {
        if(p[1]=='/'||p[1]=='!'||p[1]=='?')continue;
        char *q=p+1;while(*q&&*q!='>'&&!isspace((unsigned char)*q))q++;
        if(*q!='>')continue;char *local=p+1;
        for(char *r=local;r<q;r++)if(*r==':')local=r+1;
        if((size_t)(q-local)!=strlen(name)||memcmp(local,name,(size_t)(q-local)))continue;
        char *end=strchr(q+1,'<');if(!end||end[1]!='/')continue;
        if(after)*after=end;return q+1;
    }
    return NULL;
}
static int value(char *xml,const char *name,const char *wanted)
{
    char *at=xml,*end;while((at=leaf(at,name,&end))) { if((size_t)(end-at)==strlen(wanted)&&!memcmp(at,wanted,(size_t)(end-at)))return 1;at=end; }return 0;
}
static char *block(char *xml,const char *name,char **end)
{
    for(char *p=xml;(p=strchr(p,'<'))!=NULL;p++) {
        char *q=p+1;if(*q=='/'||*q=='?'||*q=='!')continue;
        while(*q&&*q!='>'&&!isspace((unsigned char)*q))q++;
        char *local=p+1;for(char *r=local;r<q;r++)if(*r==':')local=r+1;
        if((size_t)(q-local)!=strlen(name)||memcmp(local,name,(size_t)(q-local)))continue;
        char close[128];if((size_t)(q-p)>sizeof(close)-4)return NULL;
        close[0]='<';close[1]='/';memcpy(close+2,p+1,(size_t)(q-p-1));
        size_t n=(size_t)(q-p)+1;close[n++]='>';close[n]=0;
        char *start=strchr(q,'>');if(!start)return NULL;
        *end=strstr(start+1,close);return *end?start+1:NULL;
    }
    return NULL;
}
static unsigned number(char *xml,const char *name)
{
    char *end,*p=leaf(xml,name,&end);size_t n=0;if(!p)return 0;
    for(;p<end;p++) { if(*p<'0'||*p>'9'||n>100000)return 0;n=n*10+(unsigned)(*p-'0'); }return (unsigned)n;
}
int scan_select(struct scan_source *selected,const char *url,const struct scan_io *io)
{
    struct scan_source s={0};int e=endpoint(&s,url);if(e)return e;
    char path[512];snprintf(path,sizeof(path),"%s/ScannerCapabilities",s.base);
    struct response r;e=request(&s,io,"GET",path,NULL,1024u*1024u,&r,0);if(e)return e;
    if(r.status!=200)e=r.status==401||r.status==403?-EACCES:-ENODEV;
    char *xml=(char *)r.body;
    if(!e && (memchr(xml,0,r.size)||strstr(xml,"<!DOCTYPE")||strstr(xml,"<!ENTITY")))e=-EPROTO;
    if(!e) {
        /* Capabilities of the chosen physical input, not another source. */
        char *end=NULL,*begin=block(xml,"PlatenInputCaps",&end);
        if(begin)strcpy(s.input,"Platen");  /* l10n-ignore: eSCL InputSource */
        else { begin=block(xml,"AdfSimplexInputCaps",&end);if(begin)strcpy(s.input,"Feeder"); }  /* l10n-ignore */
        if(!begin||!end)e=-ENOTSUP;
        else {
            *end=0;
            s.width=number(begin,"MaxWidth");s.height=number(begin,"MaxHeight");
            char *cursor=begin,*profile_end=NULL,*profile;
            while((profile=block(cursor,"SettingProfile",&profile_end))) {
                char saved=*profile_end;*profile_end=0;
                s.dpi=0;s.mode[0]=s.format[0]=0;
                char *res_end=NULL,*res,*r=profile;
                while((res=block(r,"DiscreteResolution",&res_end))) {
                    char c=*res_end;*res_end=0;unsigned dpi=number(res,"XResolution");
                    if(dpi&&dpi<=1200&&number(res,"YResolution")==dpi&&(!s.dpi||dpi<s.dpi))s.dpi=dpi;
                    *res_end=c;r=res_end+2;
                }
                if(value(profile,"ColorMode","RGB24"))strcpy(s.mode,"RGB24");
                else if(value(profile,"ColorMode","Grayscale8"))strcpy(s.mode,"Grayscale8");
                if(value(profile,"DocumentFormat","image/png")||value(profile,"DocumentFormatExt","image/png"))strcpy(s.format,"image/png");
                else if(value(profile,"DocumentFormat","image/jpeg")||value(profile,"DocumentFormatExt","image/jpeg"))strcpy(s.format,"image/jpeg");
                else if(value(profile,"DocumentFormat","image/tiff")||value(profile,"DocumentFormatExt","image/tiff"))strcpy(s.format,"image/tiff");
                *profile_end=saved;
                if(s.dpi&&s.mode[0]&&s.format[0])break;
                cursor=profile_end+2;
            }
            if(!s.width||!s.height||!profile||!s.dpi||!s.mode[0]||!s.format[0])e=-ENOTSUP;
        }
    }
    free(r.body);if(!e){s.selected=1;*selected=s;}return e;
}
int scan_acquire(struct scan_source *s,const struct scan_io *io,uint8_t **data,size_t *bytes)
{
    *data=NULL;*bytes=0;if(!s->selected)return -ENODEV;
    char *xml=malloc(2048),path[1024];if(!xml)return -ENOMEM;
    int n=snprintf(xml,2048,"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<scan:ScanSettings xmlns:scan=\"http://schemas.hp.com/imaging/escl/2011/05/03\" xmlns:pwg=\"http://www.pwg.org/schemas/2010/12/sm\">"
        "<pwg:Version>2.0</pwg:Version><scan:Intent>Document</scan:Intent><scan:ScanRegions><pwg:ScanRegion>"
        "<pwg:Height>%u</pwg:Height><pwg:Width>%u</pwg:Width><pwg:XOffset>0</pwg:XOffset><pwg:YOffset>0</pwg:YOffset>"
        "</pwg:ScanRegion></scan:ScanRegions><pwg:InputSource>%s</pwg:InputSource><scan:ColorMode>%s</scan:ColorMode>"
        "<scan:XResolution>%u</scan:XResolution><scan:YResolution>%u</scan:YResolution><pwg:DocumentFormat>%s</pwg:DocumentFormat>"
        "<scan:DocumentFormatExt>%s</scan:DocumentFormatExt></scan:ScanSettings>",s->height,s->width,s->input,s->mode,s->dpi,s->dpi,s->format,s->format);
    if(n<0||n>=2048){free(xml);return -EFBIG;}
    snprintf(path,sizeof(path),"%s/ScanJobs",s->base);struct response r;
    int e=request(s,io,"POST",path,xml,1024u*1024u,&r,0);free(xml);if(e)return e;
    if(r.status!=201) { free(r.body);return r.status==409||r.status==503?-EBUSY:r.status==401||r.status==403?-EACCES:-EIO; }
    char job[512];strcpy(job,r.location);free(r.body);
    /* Never follow a scanner-controlled location onto a different machine. */
    if(!strncmp(job,"http://",7)) {
        struct scan_source target={0};if(endpoint(&target,job)||strcasecmp(s->host,target.host)||s->port!=target.port)return -EPROTO;
        strcpy(job,target.base);
    }
    size_t base=strlen(s->base);
    if(!safe_path(job)||strncmp(job,s->base,base)||job[base]!='/'||strchr(job,'?'))return -EPROTO;
    snprintf(path,sizeof(path),"%s/NextDocument",job);
    for(unsigned attempt=0;;attempt++) {
        e=request(s,io,"GET",path,NULL,SCAN_LIMIT,&r,0);
        if(e||r.status!=503||attempt==29)break;
        free(r.body);memset(&r,0,sizeof(r));
        if(io->wait&&(e=io->wait(io->ctx,1000)))break;
    }
    if(!e&&r.status!=200)e=r.status==503?-EBUSY:-EIO;
    if(!e&&!r.size)e=-EIO;
    if(!e) { *data=r.body;*bytes=r.size; }else free(r.body);
    struct response cleanup;int ce=request(s,io,"DELETE",job,NULL,65536,&cleanup,1);
    if(!ce) { if(cleanup.status!=200&&cleanup.status!=204&&cleanup.status!=404)ce=-EIO;free(cleanup.body); }
    s->cleanup_error=ce;return e;
}
static uint64_t now(void)
{ struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static int ready(struct scan_socket *s,short events)
{
    for(;;) {
        if(now()>=s->deadline)return -ETIMEDOUT;
        if(!s->cleanup&&s->checkpoint) { int e=s->checkpoint(s->ctx);if(e)return e; }
        struct pollfd p={s->fd,events,0};int n=poll(&p,1,50);
        if(n>0)return 0;if(n<0&&errno!=EINTR)return -errno;
    }
}
static int socket_open(void *ctx,const char *host,unsigned port,int cleanup)
{
    struct scan_socket *s=ctx;s->fd=-1;s->cleanup=cleanup;s->deadline=now()+(cleanup?3000:120000);
    char service[8];snprintf(service,sizeof(service),"%u",port);
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*list;
    int g=getaddrinfo(host,service,&hints,&list);if(g)return -EHOSTUNREACH;
    int e=-EHOSTUNREACH;
    for(struct addrinfo *a=list;a;a=a->ai_next) {
        s->fd=socket(a->ai_family,a->ai_socktype,a->ai_protocol);if(s->fd<0){e=-errno;continue;}
        if(fcntl(s->fd,F_SETFL,O_NONBLOCK)<0)e=-errno;
        else if(!connect(s->fd,a->ai_addr,a->ai_addrlen))e=0;
        else if(errno==EINPROGRESS) {
            e=ready(s,POLLOUT);if(!e) { int err=0;socklen_t n=sizeof(err);e=getsockopt(s->fd,SOL_SOCKET,SO_ERROR,&err,&n)?-errno:-err; }
        }else e=-errno;
        if(!e)break;close(s->fd);s->fd=-1;
    }
    freeaddrinfo(list);return e;
}
static ssize_t socket_read(void *ctx,void *p,size_t n)
{
    struct scan_socket *s=ctx;
    for(;;) { int e=ready(s,POLLIN);if(e)return e;ssize_t got=recv(s->fd,p,n,0);if(got>=0)return got;if(errno!=EAGAIN&&errno!=EINTR)return -errno; }
}
static ssize_t socket_write(void *ctx,const void *p,size_t n)
{
    struct scan_socket *s=ctx;
    for(;;) { int e=ready(s,POLLOUT);if(e)return e;ssize_t got=send(s->fd,p,n,MSG_NOSIGNAL);if(got>=0)return got;if(errno!=EAGAIN&&errno!=EINTR)return -errno; }
}
static void socket_close(void *ctx)
{ struct scan_socket *s=ctx;if(s->fd>=0)close(s->fd);s->fd=-1; }
static int socket_checkpoint(void *ctx)
{ struct scan_socket *s=ctx;return s->checkpoint?s->checkpoint(s->ctx):0; }
static int socket_wait(void *ctx,unsigned milliseconds)
{
    uint64_t until=now()+milliseconds;
    while(now()<until) {
        int e=socket_checkpoint(ctx);if(e)return e;
        struct timespec delay={.tv_sec=0,.tv_nsec=10000000};nanosleep(&delay,NULL);
    }
    return 0;
}
void scan_socket_io(struct scan_socket *s,struct scan_io *io)
{ s->fd=-1;*io=(struct scan_io){s,socket_open,socket_read,socket_write,socket_close,socket_checkpoint,socket_wait}; }
