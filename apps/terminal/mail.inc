/* Native POP3, SMTP and NNTP foreground clients. RFC 1939/5321/977/3977.
 * Shared transport/input live in internet.c. SPDX-License-Identifier: MIT */
#define MAIL_LIMIT (64u*1024u*1024u)
struct mail { struct terminal *t;int fd,kind;char line[1024]; };
static int mail_line(struct mail *m,uint64_t deadline)
{
    size_t n=0;
    for(;;) {
        unsigned char c;int got=read_bytes(m->t,m->fd,&c,1,deadline);
        if(got<=0)return got?got:-ECONNRESET;
        if(c=='\r') {
            got=read_bytes(m->t,m->fd,&c,1,deadline);
            if(got<=0)return got?got:-ECONNRESET;
            if(c!='\n')return -EPROTO;m->line[n]=0;return 0;
        }
        if(!c||c=='\n')return -EPROTO;
        if(n+1>=sizeof(m->line))return -EMSGSIZE;m->line[n++]=(char)c;
    }
}
static int mail_send(struct mail *m,const char *verb,const char *arg)
{
    char line[512];
    if(strpbrk(verb,"\r\n")||(arg&&strpbrk(arg,"\r\n")))return -EINVAL;
    int n=snprintf(line,sizeof(line),arg?"%s %s\r\n":"%s\r\n",verb,arg);
    if(n<0||(size_t)n>=sizeof(line))return -E2BIG;
    int e=send_bytes(m->t,m->fd,line,(size_t)n);erase(line,sizeof(line));return e;
}
static int mail_reply(struct mail *m,int show)
{
    unsigned code=0;uint64_t end=now_ms()+10000;
    for(unsigned lines=0;lines<64;lines++) {
        int e=mail_line(m,end);if(e)return e;
        size_t n=strlen(m->line);
        if(n>510)return -EMSGSIZE;
        if(m->kind==2) {
            if(n>=3&&!strncmp(m->line,"+OK",3)&&(n==3||m->line[3]==' ')) {
                if(show) { term_write(m->t,m->line);term_write(m->t,"\n"); }return 200;
            }
            if(n>=4&&!strncmp(m->line,"-ERR",4)&&(n==4||m->line[4]==' '))return -EACCES;
            return -EPROTO;
        }
        if(n<3||m->line[0]<'1'||m->line[0]>'5'||m->line[1]<'0'||m->line[1]>'9'||m->line[2]<'0'||m->line[2]>'9')return -EPROTO;
        unsigned value=(unsigned)(m->line[0]-'0')*100+(unsigned)(m->line[1]-'0')*10+(unsigned)(m->line[2]-'0');
        if((code&&code!=value)||(n==3?m->kind!=3:m->line[3]!=' '&&!(m->kind==3&&m->line[3]=='-')))return -EPROTO;
        code=value;if(show) { term_write(m->t,m->line);term_write(m->t,"\n"); }
        if(n==3||m->line[3]==' ')return (int)code;
    }return -E2BIG;
}
static int mail_expect(struct mail *m,int expected,int show)
{ int r=mail_reply(m,show);return r<0?r:r==expected?0:r>=400?-EACCES:-EPROTO; }
static int mail_command(struct mail *m,const char *verb,const char *arg,int expected,int show)
{ int e=mail_send(m,verb,arg);return e?e:mail_expect(m,expected,show); }
static int mail_dot_read(struct mail *m,int local)
{
    uint64_t end=now_ms()+60000;unsigned total=0;
    for(;;) {
        int e=mail_line(m,end);if(e)return e;
        if(!strcmp(m->line,"."))return 0;
        const char *line=m->line;
        if(*line=='.') { if(line[1]!='.')return -EPROTO;line++; }
        size_t n=strlen(line);if(n+2>MAIL_LIMIT-total)return -EFBIG;total+=(unsigned)n+2;
        if(local<0) { term_write(m->t,line);term_write(m->t,"\n"); }
        else {
            size_t at=0;
            while(at<n+2) {
                const char *data=at<n?line+at:&"\r\n"[at-n];size_t bytes=at<n?n-at:n+2-at;
                ssize_t done=write(local,data,bytes);if(done<0&&errno==EINTR)continue;
                if(done<=0)return done<0?-errno:-EIO;at+=(size_t)done;
            }
        }
    }
}
static int mail_download(struct mail *m,const char *verb,const char *arg,int code,const char *name)
{
    char path[FM_PATH];int e=term_path(m->t,name,path);if(e)return e;
    int local=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);if(local<0)return -errno;
    e=mail_command(m,verb,arg,code,1);if(!e)e=mail_dot_read(m,local);
    if(!e&&fsync(local))e=-errno;
    if(close(local)&&!e)e=-errno;if(e)(void)unlink(path);return e;
}
static int mail_upload(struct mail *m,FILE *file)
{
    char line[1001];size_t n=0;unsigned total=0;int cr=0;uint64_t end=now_ms()+60000;
    for(;;) {
        if(interrupted(m->t))return -EINTR;if(now_ms()>=end)return -ETIMEDOUT;
        int c=fgetc(file);
        if(c==EOF&&ferror(file))return errno?-errno:-EIO;
        if(c==EOF&&cr)return -EPROTO;
        if(c==EOF&&!n)break;
        if(c=='\n'||c==EOF) {
            if(n+2>MAIL_LIMIT-total)return -EFBIG;total+=(unsigned)n+2;
            int e=0;if(n&&line[0]=='.')e=send_bytes(m->t,m->fd,".",1);
            if(!e&&n)e=send_bytes(m->t,m->fd,line,n);
            if(!e)e=send_bytes(m->t,m->fd,"\r\n",2);
            if(e)return e;n=0;cr=0;if(c==EOF)break;
        } else {
            if(cr||c==0)return -EPROTO;if(m->kind==3&&c>127)return -EILSEQ;if(c=='\r')cr=1;
            else { if(n>=998)return -EMSGSIZE;line[n++]=(char)c; }
        }
    }
    return send_bytes(m->t,m->fd,".\r\n",3);
}
static int mail_post(struct mail *m,const char *name)
{
    char path[FM_PATH];int e=term_path(m->t,name,path);if(e)return e;
    FILE *file=fopen(path,"rb");if(!file)return -errno;
    struct stat status;
    if(fstat(fileno(file),&status))e=-errno;
    else if(!S_ISREG(status.st_mode))e=-EINVAL;
    else if(status.st_size<0||(uint64_t)status.st_size>MAIL_LIMIT)e=-EFBIG;
    if(e) { fclose(file);return e; }
    e=mail_command(m,m->kind==3?"DATA":"POST",0,m->kind==3?354:340,1);
    if(!e)e=mail_upload(m,file);fclose(file);
    if(!e)e=mail_expect(m,m->kind==3?250:240,1);return e;
}
static int mail_number(const char *s,int zero)
{ if(!*s||strlen(s)>10)return 0;unsigned n=0;for(;*s;s++) { if(*s<'0'||*s>'9'||n>(2147483647u-(unsigned)(*s-'0'))/10)return 0;n=n*10+(unsigned)(*s-'0'); }return n||zero; }
static int mail_login(struct mail *m,struct input *in,const char *user)
{
    char account[128]={0},password[128]={0};int e=0;
    if(!user) {
        term_write(m->t,_("User: "));e=input_line(in,account,sizeof(account),0);
        if(e<=0)return e?e:-EINVAL;user=account;
    }
    e=*user?mail_send(m,m->kind==2?"USER":"AUTHINFO USER",user):-EINVAL; /* l10n-ignore */
    if(!e) {
        int r=mail_reply(m,0);if(r<0)e=r;
        else if(m->kind==2?r!=200:r!=381&&r!=281)e=-EACCES;
        else if(m->kind!=2&&r==281)goto done;
    }
    if(!e) {
        term_write(m->t,_("Password: "));int r=input_line(in,password,sizeof(password),1);
        e=r<=0?r?r:-EINVAL:mail_command(m,m->kind==2?"PASS":"AUTHINFO PASS",password,m->kind==2?200:281,0); /* l10n-ignore */
    }
done:erase(account,sizeof(account));erase(password,sizeof(password));return e;
}
static int mail_address(const char *s)
{ if(!*s)return 0;for(;*s;s++)if((unsigned char)*s<=32||(unsigned char)*s>=127||*s=='<'||*s=='>')return 0;return 1; }
static int mail_client(struct terminal *t,int fd,struct input *in,int kind)
{
    struct mail *m=calloc(1,sizeof(*m));if(!m)return -ENOMEM;m->t=t;m->fd=fd;m->kind=kind;
    int e=0;
    if(kind==2)e=mail_expect(m,200,1);
    else if(kind==3) {
        e=mail_expect(m,220,1);
        if(!e) {
            e=mail_send(m,"EHLO","ciukios");int r=e?e:mail_reply(m,1);
            if(r==500||r==502)e=mail_command(m,"HELO","ciukios",250,1);
            else e=r<0?r:r==250?0:r>=400?-EACCES:-EPROTO;
        }
    } else { int r=mail_reply(m,1);e=r<0?r:r==200||r==201?0:-EACCES; }
    if(!e&&kind==2)e=mail_login(m,in,0);
    char *line=calloc(1,FM_PATH);if(!line&&!e)e=-ENOMEM;
    int sender=0,recipients=0;
    while(!e) {
        term_write(t,kind==2?"pop3> ":kind==3?"smtp> ":"news> ");
        e=input_line(in,line,FM_PATH,0);if(e<0)break;if(!e)strcpy(line,"quit");e=0;
        char *args[TERM_ARGS];int n=term_parse(line,args);if(n<0) { e=n;break; }if(!n)continue;
        const char *c=args[0];
        if(!strcasecmp(c,"quit")&&n==1) { e=mail_command(m,"QUIT",0,kind==2?200:kind==3?221:205,1);break; }
        if(!strcasecmp(c,"help")&&n==1) {
            term_write(t,kind==2?_("stat, list, uidl, get number file, top number lines file, delete number, reset, noop, quit\n"):kind==3?_("from address, to address, send message-file, reset, quit\n"):_("list, group name, article/head/body number file, next, last, auth user, post message-file, quit\n"));continue;
        }
        if(kind==2) {
            if(n==1&&(!strcasecmp(c,"stat")||!strcasecmp(c,"noop")||!strcasecmp(c,"reset")))e=mail_command(m,!strcasecmp(c,"stat")?"STAT":!strcasecmp(c,"noop")?"NOOP":"RSET",0,200,1);
            else if(n==1&&(!strcasecmp(c,"list")||!strcasecmp(c,"uidl"))) {
                e=mail_command(m,!strcasecmp(c,"list")?"LIST":"UIDL",0,200,1);if(!e)e=mail_dot_read(m,-1);
            } else if(n==2&&!strcasecmp(c,"delete")&&mail_number(args[1],0))e=mail_command(m,"DELE",args[1],200,1);
            else if(n==3&&!strcasecmp(c,"get")&&mail_number(args[1],0))e=mail_download(m,"RETR",args[1],200,args[2]);
            else if(n==4&&!strcasecmp(c,"top")&&mail_number(args[1],0)&&mail_number(args[2],1)) {
                char numbers[64];snprintf(numbers,sizeof(numbers),"%s %s",args[1],args[2]);e=mail_download(m,"TOP",numbers,200,args[3]);
            } else e=-EINVAL;
        } else if(kind==3) {
            if(n==2&&(!strcasecmp(c,"from")||!strcasecmp(c,"to"))&&mail_address(args[1])) {
                int from=!strcasecmp(c,"from");if(!from&&!sender) { e=-EINVAL;continue; }
                char address[512];int length=snprintf(address,sizeof(address),"%s:<%s>",from?"FROM":"TO",args[1]);
                if(length<0||(size_t)length>=sizeof(address))e=-E2BIG;
                else if(from)e=mail_command(m,"MAIL",address,250,1);
                else { e=mail_send(m,"RCPT",address);int r=e?e:mail_reply(m,1);e=r<0?r:r==250||r==251||r==252?0:r>=400?-EACCES:-EPROTO; }
                if(!e) { if(from) { sender=1;recipients=0; }else recipients=1; }
            } else if(n==2&&!strcasecmp(c,"send")&&sender&&recipients) { e=mail_post(m,args[1]);sender=recipients=0; }
            else if(n==1&&!strcasecmp(c,"reset")) { e=mail_command(m,"RSET",0,250,1);sender=recipients=0; }
            else e=-EINVAL;
        } else {
            if(n==2&&!strcasecmp(c,"auth"))e=mail_login(m,in,args[1]);
            else if(n==2&&!strcasecmp(c,"group"))e=mail_command(m,"GROUP",args[1],211,1);
            else if(n==1&&!strcasecmp(c,"list")) { e=mail_command(m,"LIST",0,215,1);if(!e)e=mail_dot_read(m,-1); }
            else if(n==1&&(!strcasecmp(c,"next")||!strcasecmp(c,"last")))e=mail_command(m,!strcasecmp(c,"next")?"NEXT":"LAST",0,223,1);
            else if(n==3&&mail_number(args[1],0)&&(!strcasecmp(c,"article")||!strcasecmp(c,"head")||!strcasecmp(c,"body")))
                e=mail_download(m,!strcasecmp(c,"article")?"ARTICLE":!strcasecmp(c,"head")?"HEAD":"BODY",args[1],!strcasecmp(c,"article")?220:!strcasecmp(c,"head")?221:222,args[2]);
            else if(n==2&&!strcasecmp(c,"post"))e=mail_post(m,args[1]);else e=-EINVAL;
        }
        if(line)erase(line,FM_PATH);
    }
    if(line) { erase(line,FM_PATH);free(line); }erase(m,sizeof(*m));free(m);return e;
}
