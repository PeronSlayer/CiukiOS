/* Production command state machine with deterministic transport and time.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <errno.h>
#include <assert.h>
#include <fcntl.h>
/* Linux's self-referential socket enum macros have the same numeric values
 * as CiukiOS; include them first, then use the guest constants in the model. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#include <ciuki/net.h>
#include "../../../apps/libprint/print.h"
#define CIUKI_TERMINAL_H
struct terminal {
    struct { void *ctx;void (*pump)(void *); } host;
    int interrupted,quit;
};
static char output[16384];static size_t used;
void term_write(struct terminal *t,const char *text)
{ (void)t;size_t n=strlen(text);assert(n<sizeof(output)-used);memcpy(output+used,text,n+1);used+=n; }
void term_printf(struct terminal *t,const char *format,...)
{ char text[1024];va_list args;va_start(args,format);vsnprintf(text,sizeof(text),format,args);va_end(args);term_write(t,text); }
int term_internet_command(struct terminal *t,int n,char **a)
{ (void)t;(void)n;assert(!strcasecmp(a[0],"FTP")||!strcasecmp(a[0],"TELNET")||!strcasecmp(a[0],"POP3")||!strcasecmp(a[0],"SMTP")||!strcasecmp(a[0],"NEWS"));return 47; }
static uint64_t clock_ms;static int dropped,force_error,ttl,sequence,pumps,closed,unrelated;
static uint8_t request[40];static struct sockaddr_in destination;
static int fake_clock(clockid_t c,struct timespec *out)
{ assert(c==CLOCK_MONOTONIC);clock_ms++;out->tv_sec=(time_t)(clock_ms/1000);out->tv_nsec=(long)(clock_ms%1000)*1000000;return 0; }
static int fake_socket(int family,int type,int protocol)
{ assert(family==AF_INET && (type&15)==SOCK_RAW && protocol==IPPROTO_ICMP);if(force_error) { errno=force_error;return -1; }return 21; }
static int fake_option(int fd,int level,int name,const void *value,socklen_t bytes)
{ assert(fd==21 && level==IPPROTO_IP && name==IP_TTL && bytes==4);ttl=*(const int *)value;return 0; }
static ssize_t fake_sendto(int fd,const void *data,size_t bytes,int flags,const struct sockaddr *address,socklen_t length)
{ assert(fd==21 && bytes==sizeof(request) && !flags && length==sizeof(destination));memcpy(request,data,bytes);destination=*(const struct sockaddr_in *)address;sequence++;unrelated=1;return (ssize_t)bytes; }
static int fake_poll(struct pollfd *fds,nfds_t n,int timeout)
{ assert(n==1 && timeout==10 && fds[0].fd==21);clock_ms+=10;fds[0].revents=dropped?0:POLLIN;return !dropped; }
static ssize_t fake_recvfrom(int fd,void *data,size_t bytes,int flags,struct sockaddr *address,socklen_t *length);
static int fake_close(int fd) { if(fd==61)return 0;assert(fd==21);closed++;return 0; }
static int use_mapped,use_busy;
static char capture_target[CP_PATH];static unsigned password_prompts,printer_connections;
int cp_capture_target(const char *root,unsigned port,char out[CP_PATH])
{ (void)root;if(port||!capture_target[0]){errno=ENOENT;return -1;}strcpy(out,capture_target);return 0; }
int cp_capture_set(const char *root,unsigned port,unsigned printer)
{ (void)root;assert(!port&&printer==CP_PRINTERS);capture_target[0]=0;return 0; }
int cp_capture_connect(const char *root,unsigned port,const char *target)
{ (void)root;assert(!port&&!strcmp(target,"\\\\server\\laser"));strcpy(capture_target,target);return 0; }
int term_network_password(struct terminal *t,char *out,size_t cap)
{ (void)t;assert(cap>=128);password_prompts++;if(password_prompts>2)return -EINTR;strcpy(out,password_prompts==1?"wrong":"secret");return 0; }
/* fx-gap61 NW-6/NW-12: NET LOGON against a Windows NT domain controller found as <domain><1C>. */
static unsigned dc_logons,dc_disconnects,dc_resolved;static int dc_down,dc_error;
int ciuki_netbios_resolve(const char *name,unsigned suffix,uint32_t *address)
{
    dc_resolved++;assert(suffix==0x1c);
    if(dc_down||strcmp(name,"OFFICE")) { errno=ENOENT;return -1; }
    *address=0x050200c0u;return 0;   /* 192.0.2.5 */
}
static int fake_open(const char *name,int flags,...)
{ assert(!strcmp(name,"/dev/net")&&flags==O_RDONLY);return 61; }
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{
    if(op==NET_GET_COUNTERS) {
        struct ciuki_net_counters *q=record;assert(fd==61&&size==sizeof(*q));q->rx_bytes=1234;q->tx_bytes=5678;
        q->rx_unicast=40;q->rx_nonunicast=2;q->tx_unicast=17;q->rx_discards=3;return 0;
    }
    struct ciuki_network_mapping *q=record;
    assert(fd==61&&op==NET_PROVIDER_CONTROL&&size==sizeof(*q)&&q->size==size&&q->version==1);
    if(q->operation==CIUKI_NETWORK_ENUM) {
        if(q->index||!use_mapped) { errno=ENOENT;return -1; }
        q->letter='Z';q->connected=1;q->flags=CIUKI_NETWORK_REMEMBER;strcpy(q->target,"\\\\server\\share");return 0;
    }
    if(!q->letter && q->operation==CIUKI_NETWORK_MAP){
        assert(q->flags==(CIUKI_NETWORK_PRINT|CIUKI_NETWORK_SAVE_PASSWORD)&&!strcmp(q->target,"\\\\server\\laser"));
        if(strcmp(q->password,"secret")){memset(q->password,0,sizeof(q->password));errno=EACCES;return -1;}
        printer_connections++;memset(q->password,0,sizeof(q->password));return 0;
    }
    if(!q->letter) {   /* NET LOGON: one kernel domain logon request, no connection left behind */
        assert(q->operation==CIUKI_NETWORK_DOMAIN_LOGON&&!strcmp(q->target,"\\\\192.0.2.5")&&!strcmp(q->target+12,"RETROBOX"));
        assert(!strcmp(q->user,"alice")&&!strcmp(q->domain,"OFFICE")&&!strcmp(q->password,"secret")&&!q->flags);
        memset(q->password,0,sizeof(q->password));
        if(dc_error) { errno=dc_error;return -1; }
        dc_logons++;dc_disconnects++;memset(q->target,0,sizeof(q->target));
        if(dc_logons==1)strcpy(q->target,"\\\\192.0.2.5\\NETLOGON\\alice.bat");
        q->index=1;return 0;
    }
    assert(q->letter=='Z');
    if(q->operation==CIUKI_NETWORK_MAP) {
        assert(!strcmp(q->target,"\\\\server\\share")&&!strcmp(q->user,"owner")&&!strcmp(q->domain,"WORKGROUP")&&!strcmp(q->password,"secret"));
        use_mapped=1;memset(q->password,0,sizeof(q->password));return 0;
    }
    assert(q->operation==CIUKI_NETWORK_DISCONNECT);
    if(use_busy&&!(q->flags&CIUKI_NETWORK_FORCE)) { errno=EBUSY;return -1; }
    use_mapped=0;return 0;
}
static int fake_getpid(void) { return 0x5326; }
int ciuki_hosts_reverse4(uint32_t ip,char *name,size_t cap) { (void)ip;(void)name;(void)cap;return -1; }
static int dns_pending,dns_cancels;
int ciuki_resolve4_begin(const char *name,struct ciuki_resolve_query *q)
{
    *q=(struct ciuki_resolve_query){.size=sizeof(*q),.version=2,.address=0x0100007f,.status=!strcmp(name,"unknown")?1:dns_pending?4:0,.token=17};return 0;
}
int ciuki_resolve4_query(struct ciuki_resolve_query *q)
{ assert(q->token==17);if(q->action==CIUKI_RESOLVE_CANCEL)dns_cancels++;else q->status=4;return 0; }
static int fake_nanosleep(const struct timespec *d,struct timespec *r)
{ (void)r;clock_ms+=(uint64_t)d->tv_nsec/1000000;return 0; }
static void pump(void *context) { struct terminal *t=context;pumps++;if(t->quit)t->interrupted=1; }
int ciuki_net_info(unsigned operation,void *record,uint32_t bytes)
{
    if(operation==CIUKI_NET_INFO_CONFIG) {
        assert(bytes==sizeof(struct ciuki_net_control));struct ciuki_net_control *r=record;unsigned index=r->index;
        *r=(struct ciuki_net_control){.size=sizeof(*r),.version=1,.count=1,.index=index,.link=CIUKI_NET_LINK_UP,
            .address=0x640200c0,.mask=0x00ffffff,.gateway=0x010200c0,.dns={0x350200c0},.config={.dhcp=1},.rx_packets=42,.tx_packets=17};
        strcpy(r->name,"en0");strcpy(r->driver,"e100");strcpy(r->config.hostname,"CiukiOS");return 0;
    }
    if(operation==CIUKI_NET_INFO_ROUTES) {
        assert(bytes==sizeof(struct ciuki_net_routes));struct ciuki_net_routes *r=record;
        *r=(struct ciuki_net_routes){.size=sizeof(*r),.version=1,.count=1,.routes={{.gateway=0x010200c0,.interface_address=0x640200c0}}};return 0;
    }
    if(operation==CIUKI_NET_INFO_STATS) {
        assert(bytes==sizeof(struct ciuki_net_statistics));struct ciuki_net_statistics *s=record;
        *s=(struct ciuki_net_statistics){.size=sizeof(*s),.version=1,.tcp={.received=42,.sent=17},.udp={.received=9}};return 0;
    }
    assert(operation==CIUKI_NET_INFO_SOCKETS && bytes==sizeof(struct ciuki_net_socket_list));
    struct ciuki_net_socket_list *r=record;*r=(struct ciuki_net_socket_list){.size=sizeof(*r),.version=1,.count=1};
    r->sockets[0]=(struct ciuki_net_socket_info){.pid=7,.type=SOCK_STREAM,.state=CIUKI_NET_SOCKET_CONNECTED,
        .local_address=0x0100007f,.local_port=0x5000,.peer_address=0x0200007f,.peer_port=0xbb01};return 0;
}
int ciuki_net_control(unsigned operation,struct ciuki_net_control *record)
{ (void)record;assert(operation==CIUKI_NETCTL_RENEW || operation==CIUKI_NETCTL_RELEASE);errno=EPERM;return -1; }
#define clock_gettime fake_clock
#define socket fake_socket
#define setsockopt fake_option
#define sendto fake_sendto
#define poll fake_poll
#define recvfrom fake_recvfrom
#define close fake_close
#define open fake_open
#define getpid fake_getpid
#define nanosleep fake_nanosleep
/* fx-bc-net7 round 2: NBTSTAT -R preloads LMHOSTS #PRE through libciuki
 * (<ciuki/net.h> of the SDK overlay; this test resolves the kernel's). */
static int fake_netbios_preload(unsigned *loaded) { if(loaded)*loaded=0; return 0; }
#define ciuki_netbios_preload fake_netbios_preload
#include "../../../apps/terminal/network.c"
static ssize_t fake_recvfrom(int fd,void *data,size_t bytes,int flags,struct sockaddr *address,socklen_t *length)
{
    assert(fd==21 && bytes>=68 && flags==MSG_DONTWAIT && *length==sizeof(struct sockaddr_in));
    uint8_t *p=data;memset(p,0,68);p[0]=0x45;p[8]=64;p[9]=1;p[12]=127;p[15]=1;
    unsigned n=60;
    if(ttl==1) {
        n=56;p[20]=11;p[28]=0x45;p[37]=1;memcpy(p+44,&destination.sin_addr.s_addr,4);memcpy(p+48,request,8);
        p[15]=2;
    } else { memcpy(p+20,request,40);p[20]=0; }
    if(unrelated) { p[n-1]^=1;unrelated=0; }
    p[2]=(uint8_t)(n>>8);p[3]=(uint8_t)n;p[22]=p[23]=0;
    uint16_t sum=term_icmp_checksum(p+20,n-20);p[22]=(uint8_t)(sum>>8);p[23]=(uint8_t)sum;
    /* One otherwise valid reply with a different identifier must be ignored. */
    if(!unrelated && (sequence&0x10000)==0) { p[ttl==1?52:24]^=1;sequence|=0x10000;sum=term_icmp_checksum(p+20,n-20);p[23]^=(uint8_t)sum; }
    *(struct sockaddr_in *)address=(struct sockaddr_in){.sin_family=AF_INET,.sin_addr={.s_addr=ttl==1?0x0200007f:destination.sin_addr.s_addr}};
    return (ssize_t)n;
}
static int command(struct terminal *t,int argc,char **argv)
{ used=0;output[0]=0;return term_network_command(t,argc,argv); }
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);struct terminal t={.host={.pump=pump}};t.host.ctx=&t;
    char *ftp_dispatch[]={"FTP"},*telnet_dispatch[]={"TELNET"};
    assert(command(&t,1,ftp_dispatch)==47&&command(&t,1,telnet_dispatch)==47);
    char *pop_dispatch[]={"POP3"},*smtp_dispatch[]={"SMTP"},*news_dispatch[]={"NEWS"};
    assert(command(&t,1,pop_dispatch)==47&&command(&t,1,smtp_dispatch)==47&&command(&t,1,news_dispatch)==47);
    char *ipconfig[]={"ipconfig","/all"};assert(!command(&t,2,ipconfig));assert(strstr(output,"192.0.2.100") && strstr(output,"192.0.2.53"));
    char *netstat[]={"netstat"};assert(!command(&t,1,netstat) && strstr(output,"ESTABLISHED") && strstr(output,"127.0.0.2:https"));
    char *numeric[]={"netstat","-n"};assert(!command(&t,2,numeric)&&strstr(output,"127.0.0.2:443")&&strstr(output,"127.0.0.1:80"));
    char *use[]={"net","use","Z:","\\\\server\\share","secret","/USER:WORKGROUP\\owner","/PERSISTENT:YES"};
    assert(!command(&t,7,use)&&use_mapped&&strstr(output,"Drive Z:"));
    char *list[]={"net","use"};assert(!command(&t,2,list)&&strstr(output,"\\\\server\\share")&&strstr(output,"persistent"));
    char *remove[]={"net","use","Z:","/DELETE","/YES"};use_busy=1;
    assert(command(&t,4,remove)==-EBUSY&&use_mapped);assert(!command(&t,5,remove)&&!use_mapped);
    char *capture[]={"NET","USE","LPT1:","\\\\server\\laser"};
    assert(!command(&t,4,capture)&&password_prompts==2&&printer_connections==1&&!strcmp(capture_target,"\\\\server\\laser"));
    char *captured[]={"NET","USE","lpt1"};assert(!command(&t,3,captured)&&strstr(output,"\\\\server\\laser"));
    assert(!command(&t,2,list)&&strstr(output,"LPT1:"));
    char *uncapture[]={"NET","USE","LPT1:","/DELETE"};assert(!command(&t,4,uncapture)&&!capture_target[0]);
    assert(command(&t,3,captured)==-ENOENT);
    /* NET LOGON: validation, wrong password, no controller, syntax. */
    {   char *logon[]={"net","logon","alice","secret","/DOMAIN:OFFICE","/YES","/SAVEPW:NO"};
        setenv("COMPUTERNAME","RETROBOX",1);
        used=0;output[0]=0;assert(!command(&t,7,logon)&&dc_logons==1&&dc_disconnects==1&&strstr(output,"validated the logon of alice in the domain OFFICE"));
        assert(strstr(output,"Logon script: \\\\192.0.2.5\\NETLOGON\\alice.bat"));
        used=0;output[0]=0;char *qualified[]={"net","logon","OFFICE\\alice","secret"};assert(!command(&t,4,qualified)&&dc_logons==2&&dc_disconnects==2&&!strstr(output,"Logon script"));
        dc_error=EACCES;used=0;output[0]=0;assert(command(&t,5,logon)==-EACCES&&dc_logons==2&&strstr(output,"password you supplied is not correct"));
        dc_error=ECONNREFUSED;used=0;output[0]=0;assert(command(&t,5,logon)==-ECONNREFUSED&&strstr(output,"No domain server was available"));dc_error=0;
        dc_down=1;used=0;output[0]=0;assert(command(&t,5,logon)==-ENETUNREACH&&dc_logons==2&&strstr(output,"No domain server was available"));dc_down=0;
        unsigned before_resolved=dc_resolved;char *other[]={"net","logon","alice","secret","/DOMAIN:SALES"};assert(command(&t,5,other)==-ENETUNREACH&&dc_logons==2&&dc_resolved==before_resolved+1);
        char *nodomain[]={"net","logon","alice","secret"};assert(command(&t,4,nodomain)==-EINVAL);
        char *prompt[]={"net","logon","alice","?","/DOMAIN:OFFICE"};used=0;output[0]=0;assert(command(&t,5,prompt)==-EINVAL&&strstr(output,"NET LOGON user"));
        char *both[]={"net","logon","OFFICE\\alice","secret","/DOMAIN:OFFICE"};assert(command(&t,5,both)==-EINVAL);
        char *extra[]={"net","logon","alice","secret","more","/DOMAIN:OFFICE"};assert(command(&t,6,extra)==-EINVAL);
        char *toolong[]={"net","logon","alice","secret","/DOMAIN:ABCDEFGHIJKLMNOPQ"};assert(command(&t,5,toolong)==-EINVAL&&dc_logons==2);
    }
    char *stats[]={"netstat","-s"};assert(!command(&t,2,stats) && strstr(output,"TCP Statistics") && strstr(output,"Received = 42"));
    char *renew[]={"ipconfig","/renew"};assert(command(&t,2,renew)==-EPERM);
    char *ping[]={"ping","-n","2","-w","50","localhost"};assert(!command(&t,6,ping) && strstr(output,"Received = 2") && closed==1 && pumps);
    dropped=1;assert(!command(&t,6,ping) && strstr(output,"Lost = 2") && closed==2);dropped=0;
    char *trace[]={"tracert","-h","3","localhost"};assert(!command(&t,4,trace) && ttl==2 && strstr(output,"127.0.0.2") && closed==3);
    t.quit=1;assert(command(&t,6,ping)==-EINTR && closed==4);t.quit=t.interrupted=0;
    force_error=ENETDOWN;assert(command(&t,6,ping)==-ENETDOWN && closed==4);force_error=0;
    char *unknown[]={"ping","unknown"};assert(command(&t,2,unknown)==-EINVAL && strstr(output,"Cannot resolve"));
    dns_pending=1;t.quit=1;assert(command(&t,6,ping)==-EINTR && dns_cancels==1 && closed==4);t.quit=t.interrupted=dns_pending=0;
    char *filtered[]={"netstat","-sp","udp"};assert(!command(&t,3,filtered) && strstr(output,"UDP Statistics") && !strstr(output,"TCP Statistics"));
    char *ether[]={"netstat","-e"};assert(!command(&t,2,ether) && strstr(output,"RX 42")&&strstr(output,"1234  5678")&&strstr(output,"Non-unicast packets")&&strstr(output,"Unknown protocols"));
    char *routes[]={"netstat","-r"};assert(!command(&t,2,routes) && strstr(output,"192.0.2.1"));
    char *invalid[]={"netstat","-p","other"};assert(command(&t,3,invalid)==-EINVAL);
    char *bad[]={"ping","-n","0","localhost"};assert(command(&t,4,bad)==-EINVAL);
    puts("PASS G26 Terminal commands: NET LOGON domain validation, ipconfig/netstat, privilege, echo/TTL/timeout/cancel/DNS/link error and fd cleanup");return 0;
}
