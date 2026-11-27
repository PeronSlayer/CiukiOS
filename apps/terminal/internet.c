/* Windows 98 TCP/IP utility clients. RFC 959/2428 and RFC 854.
 * Native Terminal foreground input and nonblocking sockets; no shell commands.
 * SPDX-License-Identifier: MIT */
#include "terminal.h"
#include "l10n.h"
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
static void erase(void *data,size_t n) { volatile unsigned char *p=data;while(n--)*p++=0; }
static uint64_t now_ms(void)
{ struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;return (uint64_t)ts.tv_sec*1000+(unsigned long)ts.tv_nsec/1000000; }
static int interrupted(struct terminal *t)
{ if(t->host.pump)t->host.pump(t->host.ctx);return t->interrupted||t->quit; }
static int wait_socket(struct terminal *t,int fd,short events,uint64_t deadline)
{
    for(;;) {
        if(interrupted(t))return -EINTR;if(now_ms()>=deadline)return -ETIMEDOUT;
        struct pollfd p={fd,events,0};int n=poll(&p,1,10);
        if(n<0) { if(errno==EINTR)continue;return -errno; }
        if(n && (p.revents&(events|POLLHUP)))return 0;
        if(n && (p.revents&(POLLERR|POLLNVAL)))return -ECONNRESET;
    }
}
static int send_bytes(struct terminal *t,int fd,const void *data,size_t n)
{
    const unsigned char *p=data;uint64_t deadline=now_ms()+10000;
    while(n) {
        int e=wait_socket(t,fd,POLLOUT,deadline);if(e)return e;
        ssize_t sent=send(fd,p,n,MSG_NOSIGNAL);if(sent<0) { if(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK)continue;return -errno; }
        if(!sent)return -EPIPE;p+=sent;n-=(size_t)sent;
    }return 0;
}
static int read_bytes(struct terminal *t,int fd,void *data,size_t n,uint64_t deadline)
{
    for(;;) {
        int e=wait_socket(t,fd,POLLIN,deadline);if(e)return e;
        ssize_t got=recv(fd,data,n,0);if(got>=0)return (int)got;
        if(errno!=EINTR&&errno!=EAGAIN&&errno!=EWOULDBLOCK)return -errno;
    }
}
static int open_socket(struct terminal *t,struct sockaddr_in peer)
{
    int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return -errno;
    int e=fcntl(fd,F_GETFL,0);if(e<0||fcntl(fd,F_SETFL,e|O_NONBLOCK)<0) { e=-errno;goto fail; }
    if(connect(fd,(const void *)&peer,sizeof(peer))) {
        if(errno!=EINPROGRESS) { e=-errno;goto fail; }
        e=wait_socket(t,fd,POLLOUT,now_ms()+10000);if(e)goto fail;
        int error=0;socklen_t n=sizeof(error);
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n)) { e=-errno;goto fail; }
        if(error) { e=-error;goto fail; }
    }return fd;
fail:close(fd);return e;
}
struct input { struct terminal *t;size_t offset;int interactive; };
static int input_line(struct input *in,char *out,size_t capacity,int secret)
{
    struct terminal *t=in->t;size_t n=0;t->input_secret=secret;
    for(;;) {
        if(interrupted(t)) { erase(out,capacity);return -EINTR; }
        int c=-1;
        if(!in->interactive) { if(in->offset<t->in_length)c=(unsigned char)t->in_data[in->offset++]; }
        else if(t->child_length) {
            c=(unsigned char)t->child_input[0];memmove(t->child_input,t->child_input+1,--t->child_length);t->child_input[t->child_length]=0;
        } else if(!t->child_eof) { struct timespec delay={.tv_nsec=10000000};nanosleep(&delay,0);continue; }
        if(c<0||c=='\n') { out[n]=0;t->input_secret=0;return c<0&&!n?0:1; }
        if(c=='\r')continue;if(n+1>=capacity) { erase(out,capacity);return -E2BIG; }out[n++]=(char)c;
    }
}
#include "mail.inc"
struct ftp { struct terminal *t;int fd;struct sockaddr_in peer;char line[1024];int binary; };
static int ftp_reply(struct ftp *f)
{
    unsigned code=0;uint64_t deadline=now_ms()+10000;
    for(unsigned lines=0;lines<256;lines++) {
        size_t n=0;
        for(;;) { unsigned char c;int e=read_bytes(f->t,f->fd,&c,1,deadline);if(e<=0)return e?e:-ECONNRESET;
            if(c=='\n')break;if(n+1>=sizeof(f->line)||!c)return -EPROTO;if(c!='\r')f->line[n++]=(char)c; }
        f->line[n]=0;term_write(f->t,f->line);term_write(f->t,"\n");
        unsigned current=n>=4&&f->line[0]>='1'&&f->line[0]<='5'&&f->line[1]>='0'&&f->line[1]<='9'&&f->line[2]>='0'&&f->line[2]<='9'?
            (unsigned)(f->line[0]-'0')*100+(unsigned)(f->line[1]-'0')*10+(unsigned)(f->line[2]-'0'):0;
        if(!code) { if(!current||(f->line[3]!=' '&&f->line[3]!='-'))return -EPROTO;code=current; }
        if(current==code&&f->line[3]==' ')return (int)code;
    }return -EPROTO;
}
static __attribute__((noinline)) int ftp_command(struct ftp *f,const char *verb,const char *arg)
{
    if(strpbrk(verb,"\r\n")||(arg&&strpbrk(arg,"\r\n")))return -EINVAL;
    char wire[2048];int n=snprintf(wire,sizeof(wire),"%s%s%s\r\n",verb,arg?" ":"",arg?arg:"");
    if(n<0||(size_t)n>=sizeof(wire))return -E2BIG;
    int e=send_bytes(f->t,f->fd,wire,(size_t)n);erase(wire,sizeof(wire));return e?e:ftp_reply(f);
}
static int ftp_passive(struct ftp *f)
{
    int code=ftp_command(f,"EPSV",0);if(code<0)return code;unsigned port=0;
    if(code==229) {
        const char *p=strchr(f->line,'(');if(!p||!p[1]||p[1]!=p[2]||p[1]!=p[3])return -EPROTO;
        char delimiter=p[1];p+=4;unsigned digits=0;
        while(*p>='0'&&*p<='9') { if(++digits>5)return -EPROTO;port=port*10+(unsigned)(*p++-'0'); }
        if(!digits||*p++!=delimiter||*p!=')')return -EPROTO;
    } else {
        if(code!=500&&code!=501&&code!=502&&code!=504&&code!=522)return -EIO;
        code=ftp_command(f,"PASV",0);if(code<0)return code;if(code!=227)return -EIO;
        unsigned a,b,c,d,hi,lo;int used=0;const char *p=strchr(f->line,'(');
        if(!p||sscanf(p,"(%u,%u,%u,%u,%u,%u)%n",&a,&b,&c,&d,&hi,&lo,&used)!=6||!used||
           a>255||b>255||c>255||d>255||hi>255||lo>255)return -EPROTO;
        port=hi*256+lo;
    }
    if(!port||port>65535)return -EPROTO;
    /* Data always goes to the authenticated control peer, never a PASV bounce address. */
    struct sockaddr_in peer=f->peer;peer.sin_port=htons((uint16_t)port);return open_socket(f->t,peer);
}
static __attribute__((noinline)) int ftp_transfer(struct ftp *f,const char *verb,const char *remote,const char *local)
{
    int listing=!strcmp(verb,"LIST")||!strcmp(verb,"NLST"),upload=!strcmp(verb,"STOR");
    struct transfer_buffer { char path[FM_PATH],data[4096],cooked[4097]; };
    struct transfer_buffer *scratch=malloc(sizeof(*scratch));if(!scratch)return -ENOMEM;
    char *path=scratch->path,*buffer=scratch->data,*cooked=scratch->cooked;int file=-1,e=0;
    if(!listing) {
        e=term_path(f->t,local,path);if(e)goto finish;
        file=open(path,upload?O_RDONLY:O_WRONLY|O_CREAT|O_EXCL,0666);if(file<0) { e=-errno;goto finish; }
    }
    int data=ftp_passive(f);if(data<0) { e=data;goto finish; }
    int code=ftp_command(f,verb,remote);if(code!=125&&code!=150) { e=code<0?code:-EIO;close(data);goto finish; }
    int previous_cr=0;
    for(;;) {
        int n=upload?(int)read(file,buffer,sizeof(scratch->data)):read_bytes(f->t,data,buffer,sizeof(scratch->data),now_ms()+10000);
        if(n<0) { e=upload?-errno:n;break; }if(!n)break;
        if(upload) {
            if(f->binary)e=send_bytes(f->t,data,buffer,(size_t)n);
            else for(int i=0;!e&&i<n;i++) {
                if(previous_cr&&buffer[i]!='\n')e=send_bytes(f->t,data,"\0",1);
                if(!e&&buffer[i]=='\n'&&!previous_cr)e=send_bytes(f->t,data,"\r",1);
                if(!e)e=send_bytes(f->t,data,buffer+i,1);previous_cr=buffer[i]=='\r'; }
        } else if(listing) {
            for(int i=0;i<n;i++) { char text[2]={buffer[i]?buffer[i]:'?',0};term_write(f->t,text); }
        } else {
            unsigned used=0;
            for(int i=0;i<n;i++) {
                unsigned char c=(unsigned char)buffer[i];
                if(!f->binary&&previous_cr) { if(c!='\n')cooked[used++]='\r';previous_cr=0;if(!c)continue; }
                if(!f->binary&&c=='\r') { previous_cr=1;continue; }cooked[used++]=(char)c;
            }
            size_t at=0;while(at<used) { ssize_t written=write(file,cooked+at,used-at);if(written<=0) { e=written<0?-errno:-EIO;break; }at+=(size_t)written; }
        }
        if(e||interrupted(f->t)) { if(!e)e=-EINTR;break; }
    }
    if(!e&&upload&&!f->binary&&previous_cr)e=send_bytes(f->t,data,"\0",1);
    if(!e&&!upload&&!listing&&previous_cr&&write(file,"\r",1)!=1)e=-EIO;
    close(data);
    if(!e) { code=ftp_reply(f);if(code!=226&&code!=250)e=code<0?code:-EIO; }
    /* An interrupted transfer retires the control session: no stale 226 is
     * mistaken for a later operation, and no uncertain STOR is replayed. */
finish:
    if(file>=0) { if(!e&&!upload&&fsync(file))e=-errno;int closed=close(file);if(!e&&closed)e=-errno;
        if(e&&!upload)unlink(path); }
    free(scratch);return e;
}
static int ftp_client(struct terminal *t,int fd,struct sockaddr_in peer,struct input *in)
{
    struct ftp *f=calloc(1,sizeof(*f));if(!f)return -ENOMEM;f->t=t;f->fd=fd;f->peer=peer;
    char line[1024];int e=ftp_reply(f);if(e==120)e=ftp_reply(f);if(e!=220) { e=e<0?e:-EIO;goto done; }
    term_write(t,_("User: "));e=input_line(in,line,sizeof(line),0);if(e<=0) { e=e?e:-ECANCELED;goto done; }
    int code=ftp_command(f,"USER",line);erase(line,sizeof(line));
    if(code==331) { term_write(t,_("Password: "));e=input_line(in,line,sizeof(line),1);if(e<=0) { e=e?e:-ECANCELED;goto done; }
        code=ftp_command(f,"PASS",line);erase(line,sizeof(line)); }
    if(code!=230) { e=code<0?code:-EACCES;goto done; }
    e=0;
    while(!e) {
        term_write(t,"ftp> ");int got=input_line(in,line,sizeof(line),0);if(got<=0) { e=got;break; }
        char *args[TERM_ARGS];int n=term_parse(line,args);if(n<0) { e=n;break; }if(!n)continue;
        const char *cmd=args[0];code=0;
        if(!strcasecmp(cmd,"quit")||!strcasecmp(cmd,"bye")) { code=ftp_command(f,"QUIT",0);e=code<0?code:0;break; }
        else if(!strcasecmp(cmd,"binary")||!strcasecmp(cmd,"ascii")) { code=ftp_command(f,"TYPE",!strcasecmp(cmd,"binary")?"I":"A");if(code==200)f->binary=!strcasecmp(cmd,"binary"); }
        else if(!strcasecmp(cmd,"pwd"))code=ftp_command(f,"PWD",0);
        else if(!strcasecmp(cmd,"cd")&&n==2)code=ftp_command(f,"CWD",args[1]);
        else if(!strcasecmp(cmd,"delete")&&n==2)code=ftp_command(f,"DELE",args[1]);
        else if(!strcasecmp(cmd,"mkdir")&&n==2)code=ftp_command(f,"MKD",args[1]);
        else if(!strcasecmp(cmd,"rmdir")&&n==2)code=ftp_command(f,"RMD",args[1]);
        else if(!strcasecmp(cmd,"rename")&&n==3) { code=ftp_command(f,"RNFR",args[1]);if(code==350)code=ftp_command(f,"RNTO",args[2]); }
        else if(!strcasecmp(cmd,"dir")||!strcasecmp(cmd,"ls"))e=ftp_transfer(f,!strcasecmp(cmd,"dir")?"LIST":"NLST",n>1?args[1]:0,0);
        else if((!strcasecmp(cmd,"get")||!strcasecmp(cmd,"put"))&&(n==2||n==3))e=ftp_transfer(f,!strcasecmp(cmd,"get")?"RETR":"STOR",!strcasecmp(cmd,"get")?args[1]:n==3?args[2]:args[1],!strcasecmp(cmd,"get")&&n==3?args[2]:args[1]);
        else term_write(t,_("Commands: ascii binary pwd cd dir ls get put delete mkdir rmdir rename quit\n"));
        if(code<0)e=code;
    }
done:erase(line,sizeof(line));erase(f,sizeof(*f));free(f);return e;
}
/* Passive option negotiation. We never initiate WILL/DO, so there are no
 * outstanding transitions; duplicate offers do not produce response loops. */
struct telnet { unsigned state,verb,option,sub_length;unsigned char us[256],him[256],sub[64];int cr; };
static int telnet_byte(struct terminal *t,int fd,struct telnet *s,unsigned c)
{
    if(!s->state) {
        if(c==255) { s->state=1;return 0; }
        if(s->cr) { s->cr=0;if(c!='\n')term_write(t,"\r");if(!c)return 0; }
        if(c=='\r') { s->cr=1;return 0; }
        char text[2]={(char)(c?c:'?'),0};term_write(t,text);return 0;
    }
    if(s->state==1) {
        if(c==255) { s->state=0;char text[2]={(char)255,0};term_write(t,text);return 0; }
        if(c>=251&&c<=254) { s->verb=c;s->state=2;return 0; }
        if(c==250) { s->state=3;s->sub_length=0;return 0; }s->state=0;return 0;
    }
    if(s->state==2) {
        s->state=0;int enable=s->verb==251||s->verb==253;
        unsigned char *on=s->verb==251||s->verb==252?s->him:s->us;
        int accept=s->verb==251?(c==1||c==3):(c==3||c==24);
        unsigned response=0;
        if(enable&&accept) { if(!on[c]) { on[c]=1;response=s->verb==251?253:251; } }
        else if(enable)response=s->verb==251?254:252;
        else if(on[c]) { on[c]=0;response=s->verb==252?254:252; }
        if(response) { unsigned char reply[3]={255,(unsigned char)response,(unsigned char)c};return send_bytes(t,fd,reply,3); }return 0;
    }
    if(s->state==3) { if(c==255)s->state=4;else { if(s->sub_length==sizeof(s->sub))return -EPROTO;s->sub[s->sub_length++]=(unsigned char)c; }return 0; }
    if(c==240) {
        s->state=0;if(s->sub_length==2&&s->sub[0]==24&&s->sub[1]==1&&s->us[24]) {
            static const unsigned char reply[]={255,250,24,0,'D','U','M','B',255,240};return send_bytes(t,fd,reply,sizeof(reply)); }return 0;
    }
    if(c!=255)return -EPROTO;s->state=3;if(s->sub_length==sizeof(s->sub))return -EPROTO;s->sub[s->sub_length++]=255;return 0;
}
static int telnet_client(struct terminal *t,int fd,struct input *in)
{
    struct telnet *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;int e=0,sent_eof=0;char line[1024];
    term_write(t,_("Connected. Line mode; Ctrl+C disconnects.\n"));
    for(;;) {
        t->input_secret=s->him[1];
        if(interrupted(t)) { e=-EINTR;break; }
        struct pollfd ready={fd,POLLIN,0};int n=poll(&ready,1,10);if(n<0) { e=-errno;break; }
        if(n) { unsigned char bytes[512];int got=read_bytes(t,fd,bytes,sizeof(bytes),now_ms()+10000);
            if(got<=0) { e=got;break; }for(int i=0;!e&&i<got;i++)e=telnet_byte(t,fd,s,bytes[i]);if(e)break; }
        if((!in->interactive&&in->offset<t->in_length)||(in->interactive&&t->child_length)) {
            e=input_line(in,line,sizeof(line),s->him[1]);if(e<=0)break;e=0;
            for(const unsigned char *p=(void *)line;*p&&!e;p++) { e=send_bytes(t,fd,p,1);if(!e&&*p==255)e=send_bytes(t,fd,p,1); }
            erase(line,sizeof(line));if(!e)e=send_bytes(t,fd,"\r\n",2);if(e)break;
        } else if(!sent_eof&&((!in->interactive&&in->offset==t->in_length)||(in->interactive&&t->child_eof))) {
            if(shutdown(fd,SHUT_WR)&&errno!=ENOTCONN) { e=-errno;break; }sent_eof=1; /* keep reading the peer */
        }
    }
    erase(line,sizeof(line));erase(s,sizeof(*s));free(s);return e;
}
int term_internet_command(struct terminal *t,int n,char **args)
{
    if(n<2||n>3) { term_write(t,_("Usage: FTP, TELNET, POP3, SMTP or NEWS host [port]\n"));return -EINVAL; }
    static const char *const names[]={"FTP","TELNET","POP3","SMTP","NEWS"};
    static const unsigned ports[]={21,23,110,25,119};unsigned kind=0;
    while(kind<5&&strcasecmp(args[0],names[kind]))kind++;if(kind==5)return -EINVAL;
    unsigned long port=ports[kind];
    if(n==3) { char *end;port=strtoul(args[2],&end,10);if(!*args[2]||*end||!port||port>65535)return -EINVAL; }
    struct ciuki_resolve_query query={0};if(ciuki_resolve4_begin(args[1],&query))return -errno;
    while(query.status==4) {
        if(interrupted(t)) { query.action=CIUKI_RESOLVE_CANCEL;(void)ciuki_resolve4_query(&query);return -EINTR; }
        query.action=CIUKI_RESOLVE_POLL;if(ciuki_resolve4_query(&query))return -errno;
        if(query.status==4) { struct timespec delay={.tv_nsec=10000000};nanosleep(&delay,0); }
    }
    if(query.status)return -EHOSTUNREACH;
    struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr={.s_addr=query.address}};
    struct input input={.t=t,.interactive=!t->in_finite&&!t->in_data};
    if(input.interactive&&!t->host.pump)return -ENOSYS;
    int e=input.interactive?term_foreground_begin(t,TERM_FOREGROUND_CHILD):0;if(e)return e;
    int fd=open_socket(t,peer);if(fd<0)e=fd;
    else { e=kind==0?ftp_client(t,fd,peer,&input):kind==1?telnet_client(t,fd,&input):mail_client(t,fd,&input,(int)kind);close(fd); }
    t->input_secret=0;erase(t->child_input,sizeof(t->child_input));t->child_length=0;
    if(input.interactive)term_foreground_end(t);return e;
}
