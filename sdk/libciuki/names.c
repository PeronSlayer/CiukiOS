/* NetBIOS LMHOSTS/NBNS and IPv4 PTR resolver. SPDX-License-Identifier: MIT */
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include "name_wire.h"
#include "../private/machine_folders.h" /* fx-folderids: HOSTS/LMHOSTS by folder ID */
static int next_byte(void *f) { return fgetc(f); }
static uint16_t transaction(void)
{
    static uint32_t serial;struct timespec now={0};clock_gettime(CLOCK_MONOTONIC,&now);
    return (uint16_t)(__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED)^(uint32_t)now.tv_nsec^(uint32_t)getpid());
}
static uint64_t now_ms(void)
{ struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static int exchange(const unsigned char *query,size_t size,const struct sockaddr_in *server,
                    int broadcast,uint32_t *address,char *hostname,size_t cap)
{
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,IPPROTO_UDP);if(fd<0)return -1;
    int error=EHOSTUNREACH,one=1;
    if(broadcast && setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof(one))) { error=errno;goto done; }
    if(!broadcast && connect(fd,(const void *)server,sizeof(*server))) { error=errno;goto done; }
    for(unsigned attempt=0;attempt<3;attempt++) {
        if(sendto(fd,query,size,0,broadcast?(const void *)server:NULL,broadcast?sizeof(*server):0)<0) { error=errno;break; }
        uint64_t end=now_ms()+500;
        while(now_ms()<end) {
            struct pollfd p={fd,POLLIN,0};int r=poll(&p,1,50);
            if(r<0) { error=errno;goto done; }if(!r)continue;
            unsigned char response[1536];struct sockaddr_in from;socklen_t length=sizeof(from);
            ssize_t bytes=recvfrom(fd,response,sizeof(response),MSG_DONTWAIT,(void *)&from,&length);
            if(bytes<0) { if(errno==EAGAIN)continue;error=errno;goto done; }
            if(length!=sizeof(from) || from.sin_family!=AF_INET || from.sin_port!=server->sin_port ||
                (!broadcast && from.sin_addr.s_addr!=server->sin_addr.s_addr))continue;
            if(cu_name_answer(response,(size_t)bytes,query,size,address,hostname,cap)) { error=0;goto done; }
            /* fx-resolvqual: a negative answer from the server asked ends
             * its attempts; a Name Error (RCODE 3) is ENOENT. */
            unsigned rcode=broadcast ? 0 : cu_name_negative(response,(size_t)bytes,query,size);
            if(rcode) { error=rcode==3 ? ENOENT : EHOSTUNREACH;goto done; }
        }
    }
done:
    close(fd);if(error) { errno=error;return -1; }return 0;
}
/* fx-bc-nw3/nw6: Windows 98 NetBIOS name resolution: the kernel engine asks
 * WINS and broadcast in the node type's order (b/p/m/h: DHCP option 46, or
 * the Resource Kit defaults), then LMHOSTS is read here. The engine owns the
 * WINS servers (DHCP option 44 or explicit), the scope and the name cache,
 * and answers for local names (CIUKI_NETBIOS_RESOLVE). 0 resolved, 1 not
 * found there, -1 when the control is unavailable. */
static int engine_resolve(const char *name,unsigned suffix,uint32_t *address)
{
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);if(fd<0)return -1;
    uint32_t found[8]={0};
    struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.buffer=(uint32_t)(uintptr_t)found,
                                .length=sizeof(found),.command=CIUKI_NETBIOS_RESOLVE};
    memset(q.callname,' ',15);
    for(size_t i=0;name[i];i++) { unsigned c=(unsigned char)name[i];q.callname[i]=(uint8_t)(c>='a' && c<='z'?c-32:c); }
    q.callname[15]=(uint8_t)suffix;
    int r=ciuki_devctl(fd,NET_NETBIOS,&q,sizeof(q)),saved=errno;close(fd);
    if(r<0) { errno=saved;return saved==EINTR?1:-1; }
    if(!q.retcode && q.length>=4) { *address=found[0];return 0; }
    return 1;
}
static int broadcast_resolve(const unsigned char *query,size_t size,uint32_t *address)
{
    struct ciuki_net_control c={.size=sizeof(c),.version=1};
    if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c)))return -1;
    unsigned count=c.count;
    for(unsigned i=0;i<count;i++) {
        c=(struct ciuki_net_control){.size=sizeof(c),.version=1,.index=i};
        if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c)) || !c.address || !c.mask)continue;
        struct sockaddr_in server={.sin_family=AF_INET,.sin_port=htons(137),.sin_addr={.s_addr=c.address|~c.mask}};
        if(!exchange(query,size,&server,1,address,NULL,0))return 0;
        if(errno==EINTR)return -1;
    }
    return 1;
}
/* fx-bc-net7 (NW-6): #INCLUDE targets. A UNC \\server\share\file is opened as
 * //server/share/file through the network redirector; C:\path is the system
 * drive's /path and another drive letter its /mnt/<letter> mount. */
static void *lmhosts_open(void *ctx,const char *dos)
{
    (void)ctx;char path[300];size_t n=0;
    if(dos[0] && dos[1]==':' && ((dos[0]|32)>='a' && (dos[0]|32)<='z')) {
        if((dos[0]|32)!='c') { memcpy(path,"/mnt/",5);path[5]=(char)(dos[0]|32);n=6; }
        dos+=2;
    }
    for(;*dos && !cu_name_space((unsigned char)*dos) && n+1<sizeof(path);dos++)path[n++]=*dos=='\\'?'/':*dos;
    if(*dos && !cu_name_space((unsigned char)*dos))return NULL;
    path[n]=0;if(ciuki_settings_respell(path,sizeof(path)))return NULL;return n?fopen(path,"r"):NULL;
}
static void lmhosts_close(void *ctx,void *file) { (void)ctx;fclose(file); }
static int lmhosts_resolve(const char *name,unsigned suffix,uint32_t *address,unsigned flags)
{
    char spelled[96];FILE *f=fopen(ciuki_settings_path("/system/settings/LMHOSTS",spelled,sizeof(spelled)),"r");if(!f)return 0;
    struct cu_lmhosts_io io={next_byte,lmhosts_open,lmhosts_close,NULL};
    int found=cu_lmhosts_scan(&io,f,name,suffix,address,flags,0);fclose(f);return found;
}
struct preload_list { struct ciuki_netbios_preload record[CIUKI_NETBIOS_PRELOAD_MAX]; unsigned count; int overflow; };
static int preload_line(void *ctx,const char *line)
{
    struct preload_list *l=ctx;unsigned char names[3][16];int group[3];uint32_t address;
    unsigned n=cu_lmhosts_pre_records(line,names,&address,group);
    for(unsigned i=0;i<n;i++) {
        if(l->count==CIUKI_NETBIOS_PRELOAD_MAX) { l->overflow=1;return 1; }
        struct ciuki_netbios_preload *r=&l->record[l->count++];
        memcpy(r->name,names[i],16);r->address=address;r->group=(uint32_t)group[i];
    }
    return 0;
}
/* Lead decision (round 3): the boot-time preload runs as SYSTEM and reads
 * LMHOSTS from the protected system location only, so an #INCLUDE is
 * followed only when it names a file in that location (C:\SYSTEM\SETTINGS),
 * never another drive or a UNC path that an ordinary user could write. */
static void *lmhosts_open_protected(void *ctx,const char *dos)
{
    char path[300];size_t n=0;
    if(dos[0] && dos[1]==':') { if((dos[0]|32)!='c')return NULL;dos+=2; }
    for(;*dos && !cu_name_space((unsigned char)*dos) && n+1<sizeof(path);dos++)path[n++]=*dos=='\\'?'/':*dos;
    path[n]=0;
    if(strncasecmp(path,"/system/settings/",17) || !path[17] || strstr(path,"/..") || strstr(path,"//"))return NULL;
    return lmhosts_open(ctx,path);
}
static int preload_from(unsigned *loaded,void *(*opener)(void *,const char *))
{
    struct preload_list list={0},*l=&list;   /* 776 bytes: on the stack, beside the control record */
    char spelled[96];FILE *f=fopen(ciuki_settings_path("/system/settings/LMHOSTS",spelled,sizeof(spelled)),"r");
    if(f) { struct cu_lmhosts_io io={next_byte,opener,lmhosts_close,NULL};cu_lmhosts_walk(&io,f,0,preload_line,l);fclose(f); }
    if(l->overflow) { errno=E2BIG;return -1; }
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);if(fd<0)return -1;
    struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.buffer=(uint32_t)(uintptr_t)l->record,
                                .length=l->count*(uint32_t)sizeof(l->record[0]),.command=CIUKI_NETBIOS_PRELOAD};
    int r=ciuki_devctl(fd,NET_NETBIOS,&q,sizeof(q)),saved=errno;close(fd);
    if(r<0) { errno=saved;return -1; }
    if(q.retcode) { errno=EINVAL;return -1; }
    if(loaded)*loaded=q.num;
    return 0;
}
int ciuki_netbios_preload(unsigned *loaded) { return preload_from(loaded,lmhosts_open); }
int ciuki_netbios_preload_protected(unsigned *loaded) { return preload_from(loaded,lmhosts_open_protected); }
int ciuki_netbios_resolve(const char *name,unsigned suffix,uint32_t *address)
{
    if(!name || !address || suffix>255) { errno=EINVAL;return -1; }
    unsigned char query[50];size_t size=cu_nbns_query(query,transaction(),name,suffix);
    if(!size) { errno=EINVAL;return -1; }
    /* #PRE entries are in the name cache from startup: they answer before WINS and broadcast. */
    if(lmhosts_resolve(name,suffix,address,CU_LMHOSTS_PRE_ONLY))return 0;
    int r=engine_resolve(name,suffix,address);
    if(!r)return 0;
    if(r<0 && errno==EINTR)return -1;
    /* Without the kernel engine (an older kernel), broadcast directly. */
    if(r<0) { r=broadcast_resolve(query,size,address);if(!r)return 0;if(errno==EINTR)return -1; }
    if(lmhosts_resolve(name,suffix,address,0))return 0;
    errno=EHOSTUNREACH;return -1;
}
int ciuki_hosts_reverse4(uint32_t address,char *hostname,size_t cap)
{
    if(!hostname || cap<2) { errno=EINVAL;return -1; }
    char spelled[96];FILE *f=fopen(ciuki_settings_path("/system/settings/HOSTS",spelled,sizeof(spelled)),"r");
    if(f) { int found=cu_hosts_reverse(next_byte,f,address,hostname,cap);fclose(f);if(found)return 0; }
    if(address==htonl(INADDR_LOOPBACK) && cap>=10) { memcpy(hostname,"localhost",10);return 0; }
    errno=ENOENT;return -1;
}
int ciuki_reverse4(uint32_t address,char *hostname,size_t cap)
{
    if(!ciuki_hosts_reverse4(address,hostname,cap))return 0;
    if(!hostname || cap<2) { errno=EINVAL;return -1; }
    unsigned char query[90];size_t size=cu_ptr_query(query,transaction(),address);
    struct ciuki_net_control c={.size=sizeof(c),.version=1};
    if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c)))return -1;
    unsigned count=c.count;
    for(unsigned i=0;i<count;i++) {
        c=(struct ciuki_net_control){.size=sizeof(c),.version=1,.index=i};
        if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c)))continue;
        for(unsigned d=0;d<3;d++)if(c.dns[d]) {
            struct sockaddr_in server={.sin_family=AF_INET,.sin_port=htons(53),.sin_addr={.s_addr=c.dns[d]}};
            if(!exchange(query,size,&server,0,NULL,hostname,cap))return 0;
            /* A Name Error ends the lookup: no other DNS server is asked. */
            if(errno==EINTR || errno==ENOENT)return -1;
        }
    }
    errno=EHOSTUNREACH;return -1;
}
