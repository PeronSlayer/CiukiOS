/* SMB adapter for Files' existing VFS; included by vfs.c to share local I/O.
 * All transport runs on Files' workers. SPDX-License-Identifier: MIT */
#if defined(__ciuki__) || defined(__i386__)
#include "network_shared.inc"
#else
#include "network.h"
#include "smb_client.h"
#include "../desktop/profile.h"
#include <sys/socket.h>
#include <netdb.h>
#include <poll.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <time.h>
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/net.h>
#endif
#define NET_CONNECTIONS 8
#define NET_HANDLES 64
#define NET_FD 0x4000
struct net_connection {
    struct smb_client client;
    struct smb_path path;
    int socket, letter, refs, remembered;
    uint64_t deadline;
    char user[128], password[128], domain[128];
};
struct net_handle { struct net_connection *connection; uint16_t fid; uint64_t offset; };
static struct net_connection *net_connections[NET_CONNECTIONS];
static struct net_handle net_handles[NET_HANDLES];
static pthread_mutex_t net_mutex=PTHREAD_MUTEX_INITIALIZER;
static int net_loaded;
static void net_wipe(void *v,size_t n) { volatile unsigned char *p=v;while(n--)*p++=0; }
static uint64_t net_ms(void)
{ struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static int net_wait(struct net_connection *c,short events)
{
    for(;;) {
        uint64_t now=net_ms();if(now>=c->deadline)return -ETIMEDOUT;
        unsigned remaining=(unsigned)(c->deadline-now);struct pollfd p={c->socket,events,0};int r=poll(&p,1,(int)(remaining>100?100:remaining));
        if(r<0)return -errno;if(r) { if(p.revents&events)return 0;return -ECONNRESET; }
    }
}
static int net_send(void *v,const void *p,size_t n)
{
    struct net_connection *c=v;
    for(;;) { int r=net_wait(c,POLLOUT);if(r)return r;
        r=(int)send(c->socket,p,n,MSG_DONTWAIT|MSG_NOSIGNAL);if(r<0&&(errno==EAGAIN||errno==EWOULDBLOCK))continue;return r<0?-errno:r; }
}
static int net_recv(void *v,void *p,size_t n)
{
    struct net_connection *c=v;
    for(;;) { int r=net_wait(c,POLLIN);if(r)return r;
        r=(int)recv(c->socket,p,n,MSG_DONTWAIT);if(r<0&&(errno==EAGAIN||errno==EWOULDBLOCK))continue;return r<0?-errno:r; }
}
static int net_exact(struct net_connection *c,void *p,size_t n,int writing)
{
    unsigned char *b=p;
    while(n) { int r=writing?net_send(c,b,n):net_recv(c,b,n);if(r<=0)return r?r:-ECONNRESET;b+=r;n-=(unsigned)r; }
    return 0;
}
static void net_name(unsigned char *out,const char *name,unsigned suffix)
{
    unsigned char raw[16];memset(raw,' ',15);raw[15]=(unsigned char)suffix;
    size_t n=strlen(name);if(n>15)n=15;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)name[i];raw[i]=c>='a'&&c<='z'?c-32:c; }
    out[0]=32;for(unsigned i=0;i<16;i++) { out[1+i*2]=(unsigned char)('A'+(raw[i]>>4));out[2+i*2]=(unsigned char)('A'+(raw[i]&15)); }out[33]=0;
}
static int net_tcp(struct net_connection *c,uint32_t address,unsigned port)
{
    c->socket=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,IPPROTO_TCP);if(c->socket<0)return -errno;
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr={.s_addr=address}};
    int r=connect(c->socket,(const void *)&a,sizeof(a));
    if(r && errno!=EINPROGRESS && errno!=EWOULDBLOCK)r=-errno;
    else if(r) {
        r=net_wait(c,POLLOUT);
        if(!r) { int error=0;socklen_t size=sizeof(error);r=getsockopt(c->socket,SOL_SOCKET,SO_ERROR,&error,&size)?-errno:-error; }
    }
    if(r) { close(c->socket);c->socket=-1;return r; }
    if(port==139) {
        unsigned char request[72]={0x81,0,0,68},response[4];
        struct in_addr numeric;const char *called=inet_pton(AF_INET,c->path.server,&numeric)==1?"*SMBSERVER":c->path.server;
        net_name(request+4,called,0x20);net_name(request+38,"CIUKIOS",0);
        r=net_exact(c,request,sizeof(request),1);if(!r)r=net_exact(c,response,sizeof(response),0);
        if(!r && (response[0]!=0x82||response[1]||response[2]||response[3]))r=-ECONNREFUSED;
        if(r) { close(c->socket);c->socket=-1; }
    }
    return r;
}
static int net_connect(struct net_connection *c)
{
    if(c->socket>=0) { close(c->socket);c->socket=-1; }
    uint32_t address;struct addrinfo hint={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*a=NULL;
    int resolved=getaddrinfo(c->path.server,NULL,&hint,&a);
    if(!resolved&&a) { address=((struct sockaddr_in *)a->ai_addr)->sin_addr.s_addr;freeaddrinfo(a); }
    else {
        if(a)freeaddrinfo(a);
#if defined(__ciuki__) || defined(__i386__)
        if(ciuki_netbios_resolve(c->path.server,0x20,&address))return -errno;
#else
        return -EHOSTUNREACH;
#endif
    }
    /* A direct-hosted connection and the RFC1002 session each get a bounded
     * attempt; never try a second dialect/security mode on an established SMB. */
    c->deadline=net_ms()+3000;int r=net_tcp(c,address,445);
    if(r&&r!=-EINTR&&r!=-ECANCELED&&r!=-ENOMEM) { c->deadline=net_ms()+3000;r=net_tcp(c,address,139); }
    if(r)return r;
    c->deadline=net_ms()+10000;
    r=smb_session(&c->client,(struct smb_io){c,net_send,net_recv},&c->path,c->user,c->password,c->domain);
    if(r) { close(c->socket);c->socket=-1;c->client.dead=1; }
    return r;
}
static int net_ready(struct net_connection *c)
{
    if(c->client.dead||c->socket<0) {
        if(c->refs)return -ENOTCONN;
        int r=net_connect(c);if(r)return r;
    }
    c->deadline=net_ms()+10000;return 0;
}
static void net_release(struct net_connection *c)
{
    if(c->socket>=0) { c->deadline=net_ms()+1000;if(!c->client.dead)(void)smb_disconnect(&c->client);close(c->socket); }
    net_wipe(c,sizeof(*c));free(c);
}
void fm_network_shutdown(void)
{
    pthread_mutex_lock(&net_mutex);
    for(unsigned i=0;i<NET_CONNECTIONS;i++)if(net_connections[i]) { net_release(net_connections[i]);net_connections[i]=NULL; }
    memset(net_handles,0,sizeof(net_handles));pthread_mutex_unlock(&net_mutex);
}
/* No passwords are persisted. Remembered guest mappings reconnect silently;
 * authenticated mappings need their password again in Map Network Drive. */
static void net_profile_path(char *out,size_t cap)
{ const char *root=profile_root_path();snprintf(out,cap,"%s/network-drives.cfg",root?root:profile_home()); }
static int net_save(void)
{
    char path[160],temp[176];net_profile_path(path,sizeof(path));snprintf(temp,sizeof(temp),"%s.XXXXXX",path);
    int fd=mkstemp(temp);if(fd<0)return -errno;int r=0;
    for(unsigned i=0;i<NET_CONNECTIONS && !r;i++) {
        struct net_connection *c=net_connections[i];if(!c||!c->letter||!c->remembered)continue;
        char line[SMB_PATH+512];int n=snprintf(line,sizeof(line),"%c\t\\\\%s\\%s%s\t%s\t%s\n",c->letter,c->path.server,c->path.share,!strcmp(c->path.path,"\\")?"":c->path.path,c->user,c->domain);
        if(n<0||(size_t)n>=sizeof(line)) { r=-ENAMETOOLONG;break; }
        for(int at=0;at<n;) { int count=(int)write(fd,line+at,(size_t)(n-at));if(count<=0) { r=count<0?-errno:-EIO;break; }at+=count; }
    }
    if(!r&&fsync(fd))r=-errno;if(close(fd)&&!r)r=-errno;
    if(!r&&rename(temp,path))r=-errno;if(r)unlink(temp);return r;
}
static void net_load(void)
{
    if(net_loaded)return;net_loaded=1;
    char path[160];net_profile_path(path,sizeof(path));FILE *f=fopen(path,"r");if(!f)return;
    char line[SMB_PATH+512];unsigned count=0;
    while(count<NET_CONNECTIONS && fgets(line,sizeof(line),f)) {
        size_t n=strlen(line);if(!n||line[n-1]!='\n')break;line[n-1]=0;
        char *unc=strchr(line,'\t');if(!unc||unc!=line+1||line[0]<'D'||line[0]>'Z')continue;*unc++=0;
        char *user=strchr(unc,'\t');if(!user)continue;*user++=0;
        char *domain=strchr(user,'\t');if(!domain)continue;*domain++=0;
        if(strlen(user)>=128||strlen(domain)>=128||strpbrk(domain,"\r\t"))continue;
        struct smb_path p;if(smb_parse_unc(unc,&p))continue;
        int duplicate=0;for(unsigned i=0;i<count;i++)if(net_connections[i]->letter==line[0])duplicate=1;
        if(duplicate)continue;
        struct net_connection *c=calloc(1,sizeof(*c));if(!c)break;
        c->socket=-1;c->path=p;c->letter=line[0];c->remembered=1;strcpy(c->user,user);strcpy(c->domain,domain);
        net_connections[count++]=c;
    }
    fclose(f);
}
static int net_letter(const char *path)
{
    if(!strncmp(path,"/mnt/",5)&&path[5]&&!path[6])return path[5]>='a'&&path[5]<='z'?path[5]-32:0;
    if(!strncmp(path,"/mnt/",5)&&path[5]&&path[6]=='/')return path[5]>='a'&&path[5]<='z'?path[5]-32:0;
    return 0;
}
static int net_lookup(const char *path,struct net_connection **connection,char remote[SMB_PATH])
{
    net_load();
    int letter=net_letter(path);struct smb_path unc;int is_unc=path[0]=='/'&&path[1]=='/';
    if(is_unc) { int r=smb_parse_unc(path,&unc);if(r)return r; }
    else if(!letter)return 0;
    for(unsigned i=0;i<NET_CONNECTIONS;i++) {
        struct net_connection *c=net_connections[i];if(!c)continue;
        if(is_unc ? !strcasecmp(c->path.server,unc.server)&&!strcasecmp(c->path.share,unc.share) : c->letter==letter) {
            if(!is_unc) { char local[8]="/mnt/z";local[5]=(char)(letter+32);struct stat st;if(!stat(local,&st))return -EBUSY; }
            int r;
            if(is_unc) { strcpy(remote,unc.path);r=0; }
            else {
                /* A mapped subfolder is the root of the redirected drive.
                 * Normalize its suffix separately so .. cannot escape it. */
                char *scratch=malloc(SMB_PATH*2);r=scratch?0:-ENOMEM;
                if(!r)r=smb_normalize(path+6,scratch+SMB_PATH);
                if(!r) {
                    const char *suffix=!strcmp(scratch+SMB_PATH,"\\")?"":scratch+SMB_PATH;
                    int n=snprintf(scratch,SMB_PATH,"%s%s",c->path.path,suffix);
                    r=n<0||n>=SMB_PATH?-ENAMETOOLONG:smb_normalize(scratch,remote);
                }
                free(scratch);
            }
            if(r)return r;*connection=c;return 1;
        }
    }
    if(!is_unc)return 0;
    unsigned slot;for(slot=0;slot<NET_CONNECTIONS&&net_connections[slot];slot++);
    if(slot==NET_CONNECTIONS)return -ENFILE;
    struct net_connection *c=calloc(1,sizeof(*c));if(!c)return -ENOMEM;c->socket=-1;c->path=unc;
    net_connections[slot]=c;strcpy(remote,unc.path);*connection=c;return 1;
}
int fm_network_action(struct files_network_request *q)
{
    if(!q)return -EINVAL;
    if(q->query) { net_wipe(q->password,sizeof(q->password));return -ENOSYS; }
    int letter=q->drive[0];if(letter>='a'&&letter<='z')letter-=32;
    if(letter<'D'||letter>'Z'||(q->drive[1]&&q->drive[1]!=':')||q->drive[2]||strpbrk(q->user,"\t\r\n")||strpbrk(q->domain,"\t\r\n")) {
        net_wipe(q->password,sizeof(q->password));return -EINVAL;
    }
    pthread_mutex_lock(&net_mutex);int r=0;unsigned slot=NET_CONNECTIONS,empty=NET_CONNECTIONS;
    net_load();
    for(unsigned i=0;i<NET_CONNECTIONS;i++) {
        if(!net_connections[i]&&empty==NET_CONNECTIONS)empty=i;
        if(net_connections[i]&&net_connections[i]->letter==letter)slot=i;
    }
    if(q->disconnect) {
        if(slot==NET_CONNECTIONS)r=-ENOENT;
        else if(net_connections[slot]->refs)r=-EBUSY;
        else { struct net_connection *old=net_connections[slot];net_connections[slot]=NULL;r=old->remembered?net_save():0;if(r)net_connections[slot]=old;else net_release(old); }
    } else {
        char drive[8]="/mnt/z";drive[5]=(char)(letter+32);struct stat st;
        if(!stat(drive,&st))r=-EEXIST;
        struct smb_path unc;if(!r)r=smb_parse_unc(q->unc,&unc);
        if(!r && slot!=NET_CONNECTIONS && net_connections[slot]->refs)r=-EBUSY;
        if(!r&&slot==NET_CONNECTIONS)slot=empty;
        if(!r&&slot==NET_CONNECTIONS)r=-ENFILE;
        struct net_connection *c=NULL;
        if(!r) { c=calloc(1,sizeof(*c));if(!c)r=-ENOMEM; }
        if(!r) {
            c->socket=-1;c->path=unc;c->letter=letter;c->remembered=q->remember;
            strcpy(c->user,q->user);strcpy(c->password,q->password);strcpy(c->domain,q->domain);
            r=net_connect(c);
            if(!r) { struct smb_info info;r=smb_stat(&c->client,unc.path,&info);if(!r&&!(info.attributes&16))r=-ENOTDIR; }
            if(!r) {
                struct net_connection *old=net_connections[slot];net_connections[slot]=c;r=(c->remembered||(old&&old->remembered))?net_save():0;
                if(r)net_connections[slot]=old;else { if(old)net_release(old);c=NULL; }
            }
        }
        if(c)net_release(c);
    }
    net_wipe(q->password,sizeof(q->password));pthread_mutex_unlock(&net_mutex);return r;
}
static struct fm_meta net_meta(const struct smb_info *i,const struct net_connection *c)
{
    uint32_t dev=2166136261u;
    const char *parts[]={c->path.server,"/",c->path.share};
    for(unsigned j=0;j<3;j++)for(const unsigned char *p=(const void *)parts[j];*p;p++) { unsigned ch=*p;if(ch>='A'&&ch<='Z')ch+=32;dev=(dev^ch)*16777619u; }
    return (struct fm_meta){.type=i->attributes&16?FM_DIR:FM_FILE,.size=i->size,.dev=dev,
        .mode=(i->attributes&16?S_IFDIR:S_IFREG)|(i->attributes&1?0444:0666),.modified=i->modified,.attributes=i->attributes,.allocated=i->allocated,.allocated_known=!!(c->client.caps&16)};
}
struct net_emit_context { struct net_connection *connection; fm_emit emit; void *ctx; };
static int net_emit(void *v,const char *name,const struct smb_info *i)
{ struct net_emit_context *e=v;struct fm_meta m=net_meta(i,e->connection);return e->emit(name,&m,e->ctx); }
static int net_stat(const char *path,struct fm_meta *m,int *handled)
{
    pthread_mutex_lock(&net_mutex);net_load();struct net_connection *c;char remote[SMB_PATH];int r=net_lookup(path,&c,remote);*handled=r!=0;
    if(r>0) { struct smb_info i;r=net_ready(c);if(!r)r=smb_stat(&c->client,remote,&i);if(!r)*m=net_meta(&i,c); }
    pthread_mutex_unlock(&net_mutex);return r;
}
/* fx-explorer: "//NAME" alone lists the server's shares (RAP NetShareEnum
 * over IPC$), disk shares as folders and print queues as other items. */
static int net_share_emit(void *v,const char *name,const struct smb_info *i)
{
    struct net_emit_context *e=v;
    struct fm_meta m={.type=i->attributes&16?FM_DIR:FM_OTHER,.mode=i->attributes&16?S_IFDIR|0777:S_IFREG|0666,.attributes=i->attributes&16};
    return e->emit(name,&m,e->ctx);
}
static int net_list(const char *path,fm_emit emit,void *ctx,int *handled)
{
    if(path[0]=='/'&&path[1]=='/'&&path[2]&&path[2]!='/'&&!strchr(path+2,'/')) {
        char ipc[SMB_PATH];if(snprintf(ipc,sizeof(ipc),"%s/IPC$",path)>=(int)sizeof(ipc)) { *handled=1;return -ENAMETOOLONG; }
        pthread_mutex_lock(&net_mutex);struct net_connection *c;char remote[SMB_PATH];int r=net_lookup(ipc,&c,remote);*handled=1;
        if(r>0) {
            /* The server's IPC$ session uses the credentials of a share already
             * connected on it, as one Windows session per server does. */
            if(c->socket<0&&!c->user[0])for(unsigned k=0;k<NET_CONNECTIONS;k++) {
                struct net_connection *o=net_connections[k];
                if(o&&o!=c&&o->user[0]&&!strcasecmp(o->path.server,c->path.server)) { memcpy(c->user,o->user,sizeof(c->user));memcpy(c->password,o->password,sizeof(c->password));memcpy(c->domain,o->domain,sizeof(c->domain));break; }
            }
            r=net_ready(c);struct net_emit_context e={c,emit,ctx};if(!r)r=smb_shares(&c->client,net_share_emit,&e);
        }
        else if(!r)r=-ENOENT;
        pthread_mutex_unlock(&net_mutex);return r;
    }
    pthread_mutex_lock(&net_mutex);struct net_connection *c;char remote[SMB_PATH];int r=net_lookup(path,&c,remote);*handled=r!=0;
    if(r>0) { r=net_ready(c);struct net_emit_context e={c,emit,ctx};if(!r)r=smb_list(&c->client,remote,net_emit,&e); }
    pthread_mutex_unlock(&net_mutex);return r;
}
/* fx-explorer: a copied item keeps its modification time and attributes on
 * a share too (MS-CIFS SET_FILE_BASIC_INFO / SET_INFORMATION). */
static int net_metadata(const char *path,const struct fm_meta *m,int *handled)
{
    pthread_mutex_lock(&net_mutex);net_load();struct net_connection *c;char remote[SMB_PATH];int r=net_lookup(path,&c,remote);*handled=r!=0;
    if(r>0) {
        int only_time=!!(m->time_mask&FM_TIME_ONLY_MODIFIED);
        struct smb_info i={.modified=(m->type==FM_FILE||only_time)?m->modified:0,.attributes=only_time?0u:m->attributes&(m->type==FM_DIR?0x17u:0x27u)};
        r=net_ready(c);if(!r)r=smb_set_basic(&c->client,remote,-1,&i,only_time?SMB_SET_MODIFIED:SMB_SET_ATTRIBUTES|(m->type==FM_FILE?SMB_SET_MODIFIED:0u));
    }
    pthread_mutex_unlock(&net_mutex);return r;
}
static int net_volumes(fm_emit emit,void *ctx)
{
    pthread_mutex_lock(&net_mutex);net_load();int r=0;
    for(unsigned i=0;i<NET_CONNECTIONS&&!r;i++) {
        struct net_connection *c=net_connections[i];if(!c||!c->letter)continue;
        char name[2]={(char)(c->letter+32),0};struct smb_info info={.attributes=16};struct fm_meta m=net_meta(&info,c);r=emit(name,&m,ctx);
    }
    pthread_mutex_unlock(&net_mutex);return r;
}
static int net_mutate(const char *path,const char *other,int kind,int *handled)
{
    pthread_mutex_lock(&net_mutex);struct net_connection *c,*d;char remote[SMB_PATH],target[SMB_PATH];int r=net_lookup(path,&c,remote);*handled=r!=0;
    if(r>0) {
        r=0;
        if(kind==3) { r=net_lookup(other,&d,target);if(r>=0)r=r&&d==c?0:-EXDEV; }
        if(!r)r=net_ready(c);
        if(!r)r=kind==0?smb_mkdir(&c->client,remote):kind==1?smb_unlink(&c->client,remote):kind==2?smb_rmdir(&c->client,remote):smb_rename(&c->client,remote,target);
    } else if(!r&&other) { r=net_lookup(other,&d,target);if(r) { *handled=1;if(r>0)r=-EXDEV; } }
    pthread_mutex_unlock(&net_mutex);return r;
}
static int net_open(const char *path,int create,int *handled)
{
    pthread_mutex_lock(&net_mutex);struct net_connection *c;char remote[SMB_PATH];int r=net_lookup(path,&c,remote);*handled=r!=0;
    if(r>0) {
        unsigned i;for(i=0;i<NET_HANDLES&&net_handles[i].connection;i++) { }
        r=i==NET_HANDLES?-EMFILE:net_ready(c);
        if(!r) { uint16_t fid;struct smb_info info;r=smb_open(&c->client,remote,create?O_WRONLY|O_CREAT|O_EXCL:O_RDONLY,&fid,&info);if(!r) { net_handles[i]=(struct net_handle){c,fid,0};c->refs++;r=NET_FD+(int)i; } }
    }
    pthread_mutex_unlock(&net_mutex);return r;
}
static int net_io(int fd,void *buf,unsigned n,int kind,int *handled)
{
    *handled=fd>=NET_FD&&fd<NET_FD+NET_HANDLES;if(!*handled)return 0;
    pthread_mutex_lock(&net_mutex);struct net_handle *h=&net_handles[fd-NET_FD];int r;
    if(!h->connection)r=-EBADF;
    else {
        struct net_connection *c=h->connection;r=net_ready(c);
        if(!r)r=kind==0?smb_read(&c->client,h->fid,h->offset,buf,n):kind==1?smb_write(&c->client,h->fid,h->offset,buf,n):kind==2?smb_flush(&c->client,h->fid):smb_close(&c->client,h->fid);
        if(kind<2&&r>0)h->offset+=(unsigned)r;
        if(kind==3) { c->refs--;memset(h,0,sizeof(*h)); }
    }
    pthread_mutex_unlock(&net_mutex);return r;
}
#endif
