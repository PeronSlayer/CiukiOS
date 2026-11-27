/* Interactive IPv4 diagnostics over the existing native socket API.
 * SPDX-License-Identifier: MIT */
#include "terminal.h"
#include "l10n.h"
#include "icmp.h"
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include "network_use.inc"
#include "nettime.h"
#include <ciuki/timezone.h>
#include <time.h>
extern int term_internet_command(struct terminal *,int,char **);
static const char *service_port(unsigned port,unsigned protocol,char numeric[8])
{
    static const struct { unsigned port;const char *name; } ports[]={
        {20,"ftp-data"},{21,"ftp"},{22,"ssh"},{23,"telnet"},{25,"smtp"},{53,"domain"},
        {67,"bootps"},{68,"bootpc"},{69,"tftp"},{80,"http"},{110,"pop3"},{111,"sunrpc"},
        {119,"nntp"},{123,"ntp"},{135,"epmap"},{137,"netbios-ns"},{138,"netbios-dgm"},
        {139,"netbios-ssn"},{143,"imap"},{161,"snmp"},{162,"snmptrap"},{443,"https"},{445,"microsoft-ds"}};
    (void)protocol;
    for(unsigned i=0;i<sizeof(ports)/sizeof(ports[0]);i++)if(port==ports[i].port)return ports[i].name;
    snprintf(numeric,8,"%u",port);return numeric;
}
static uint64_t milliseconds(void)
{ struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static void ip_text(char out[16],uint32_t ip)
{ const uint8_t *b=(const void *)&ip;snprintf(out,16,"%u.%u.%u.%u",b[0],b[1],b[2],b[3]); }
static int config(struct terminal *t,int argc,char **argv,int statistics)
{
    unsigned op=CIUKI_NETCTL_GET;
    if(argc==2) {
        if(statistics) { if(strcasecmp(argv[1],"-s"))return -EINVAL; }
        else if(!strcasecmp(argv[1],"/renew"))op=CIUKI_NETCTL_RENEW;
        else if(!strcasecmp(argv[1],"/release"))op=CIUKI_NETCTL_RELEASE;
        else if(strcasecmp(argv[1],"/all"))return -EINVAL;
    } else if(argc!=1)return -EINVAL;
    struct ciuki_net_control r={.size=sizeof(r),.version=1};
    if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&r,sizeof(r))) { if(errno==ENODEV) { term_write(t,_("No network adapters.\n"));return 0; }return -errno; }
    unsigned count=r.count;
    for(unsigned i=0;i<count;i++) {
        r=(struct ciuki_net_control){.size=sizeof(r),.version=1,.index=i};
        if(ciuki_net_info(CIUKI_NET_INFO_CONFIG,&r,sizeof(r))) { if(errno==ENODEV) { term_write(t,_("No network adapters.\n"));return 0; }return -errno; }
        if(op!=CIUKI_NETCTL_GET && !r.config.dhcp) { term_printf(t,_("%s: DHCP is not enabled.\n"),r.name);continue; }
        if(op!=CIUKI_NETCTL_GET && ciuki_net_control(op,&r))return -errno;
        if(statistics) {
            struct ciuki_net_counters q={.version=1,.size=sizeof(q),.index=i};
            int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
            int e=ciuki_devctl(fd,NET_GET_COUNTERS,&q,sizeof(q));int saved=e<0?-errno:0;close(fd);if(saved)return saved;
            term_printf(t,_("%s (%s)  RX %llu  TX %llu\n                         Received          Sent\n"),r.name,r.driver,
                (unsigned long long)r.rx_packets,(unsigned long long)r.tx_packets);
            term_printf(t,_("Bytes                    %llu  %llu\nUnicast packets          %llu  %llu\nNon-unicast packets      %llu  %llu\nDiscards                 %llu  %llu\nErrors                   %llu  %llu\nUnknown protocols        %llu\n"),
                (unsigned long long)q.rx_bytes,(unsigned long long)q.tx_bytes,
                (unsigned long long)q.rx_unicast,(unsigned long long)q.tx_unicast,
                (unsigned long long)q.rx_nonunicast,(unsigned long long)q.tx_nonunicast,
                (unsigned long long)q.rx_discards,(unsigned long long)q.tx_discards,
                (unsigned long long)q.rx_errors,(unsigned long long)q.tx_errors,(unsigned long long)q.rx_unknown);
        } else {
            char ip[16],mask[16],gateway[16];ip_text(ip,r.address);ip_text(mask,r.mask);ip_text(gateway,r.gateway);
            term_printf(t,_("%s (%s)  %s\n  IP Address: %s\n  Subnet Mask: %s\n  Default Gateway: %s\n"),r.name,r.driver,r.link==CIUKI_NET_LINK_UP?C_("link state","connected"):C_("link state","disconnected"),ip,mask,gateway);
            if(argc==2) {
                term_printf(t,_("  Host: %s  DHCP: %s\n  MAC: %02x:%02x:%02x:%02x:%02x:%02x\n"),r.config.hostname,r.config.dhcp?C_("DHCP state","yes"):C_("DHCP state","no"),r.mac[0],r.mac[1],r.mac[2],r.mac[3],r.mac[4],r.mac[5]);
                for(unsigned d=0;d<3;d++)if(r.dns[d]) { ip_text(ip,r.dns[d]);term_printf(t,_("  DNS: %s\n"),ip); }
                term_printf(t,_("  Lease: %u seconds, %u remaining\n"),r.lease_seconds,r.lease_remaining);
            }
        }
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted)return -EINTR;
    }
    if(!count)term_write(t,_("No network adapters.\n"));
    return 0;
}
struct netstat_options { int all,numeric,statistics,ethernet,routes;unsigned protocol,interval; };
static int netstat_options(int argc,char **argv,struct netstat_options *o)
{
    *o=(struct netstat_options){0};
    for(int i=1;i<argc;i++) {
        if(argv[i][0]=='-') {
            if(!argv[i][1])return -EINVAL;
            for(const char *p=argv[i]+1;*p;p++)switch(*p>='A' && *p<='Z'?*p+32:*p) {
            case 'a':o->all=1;break;case 'n':o->numeric=1;break;
            case 's':o->statistics=1;break;case 'e':o->ethernet=1;break;case 'r':o->routes=1;break;
            case 'p':
                if(p[1] || ++i==argc)return -EINVAL;
                if(!strcasecmp(argv[i],"tcp"))o->protocol=IPPROTO_TCP;
                else if(!strcasecmp(argv[i],"udp"))o->protocol=IPPROTO_UDP;
                else if(!strcasecmp(argv[i],"ip"))o->protocol=255;
                else if(!strcasecmp(argv[i],"icmp"))o->protocol=IPPROTO_ICMP;
                else return -EINVAL;
                break;
            default:return -EINVAL;
            }
        } else {
            char *end;unsigned long n=strtoul(argv[i],&end,10);
            if(!*argv[i] || *end || !n || n>86400 || o->interval || i!=argc-1)return -EINVAL;
            o->interval=(unsigned)n;
        }
    }
    if(o->protocol && o->protocol!=IPPROTO_TCP && o->protocol!=IPPROTO_UDP && !o->statistics)return -EINVAL;
    return 0;
}
static void protocol_stats(struct terminal *t,const char *name,const struct ciuki_net_protocol_stats *s)
{
    term_printf(t,_("%s Statistics\n  Received = %u\n  Sent = %u\n  Discarded = %u\n  Errors = %u\n  Checksum Errors = %u\n  Length Errors = %u\n  Memory Errors = %u\n  Protocol Errors = %u\n"),
        name,s->received,s->sent,s->dropped,s->errors,s->checksum_errors,s->length_errors,s->memory_errors,s->protocol_errors);
}
static int netstat_once(struct terminal *t,const struct netstat_options *o)
{
    if(o->ethernet) { char *args[]={"NETSTAT","-s"};int e=config(t,2,args,1);if(e)return e; }
    if(o->routes) {
        struct ciuki_net_routes routes;
        if(ciuki_net_info(CIUKI_NET_INFO_ROUTES,&routes,sizeof(routes)))return -errno;
        if(routes.version!=1 || routes.size!=sizeof(routes) || routes.count>CIUKI_NET_ROUTES_MAX)return -EIO;
        term_write(t,_("Destination      Netmask          Gateway          Interface\n"));
        for(unsigned i=0;i<routes.count;i++) {
            struct ciuki_net_route *r=&routes.routes[i];char ip[16],mask[16],gw[16],net[16];
            ip_text(ip,r->interface_address);ip_text(mask,r->mask);ip_text(gw,r->gateway);ip_text(net,r->destination);
            term_printf(t,"%-16s %-16s %-16s %s\n",net,mask,gw,ip);
        }
    }
    if(o->statistics) {
        struct ciuki_net_statistics s;
        if(ciuki_net_info(CIUKI_NET_INFO_STATS,&s,sizeof(s)))return -errno;
        if(s.size!=sizeof(s) || s.version!=1)return -EIO;
        if(!o->protocol || o->protocol==255)protocol_stats(t,"IPv4",&s.ip);
        if(!o->protocol || o->protocol==IPPROTO_ICMP)protocol_stats(t,"ICMP",&s.icmp);
        if(!o->protocol || o->protocol==IPPROTO_TCP) {
            protocol_stats(t,"TCP",&s.tcp);
            term_printf(t,_("  Active Opens = %u\n  Passive Opens = %u\n  Failed Connection Attempts = %u\n  Reset Connections = %u\n  Current Connections = %u\n  Segments Received = %u\n  Segments Sent = %u\n  Segments Retransmitted = %u\n  Receive Errors = %u\n  Resets Sent = %u\n"),s.tcp_active_opens,s.tcp_passive_opens,s.tcp_failed_connects,s.tcp_resets,s.tcp_connections,s.tcp_received,s.tcp_sent,s.tcp_retransmitted,s.tcp_receive_errors,s.tcp_reset_segments);
        }
        if(!o->protocol || o->protocol==IPPROTO_UDP) {
            protocol_stats(t,"UDP",&s.udp);term_printf(t,_("  No Ports = %u\n  Receive Errors = %u\n"),s.udp_no_ports,s.udp_receive_errors);
        }
    }
    if(o->statistics || o->ethernet || o->routes)return 0;
    struct ciuki_net_socket_list *list=malloc(sizeof(*list));if(!list)return -ENOMEM;
    if(ciuki_net_info(CIUKI_NET_INFO_SOCKETS,list,sizeof(*list))) { int e=errno;free(list);return -e; }
    if(list->version!=1 || list->size!=sizeof(*list) || list->count>CIUKI_SOCKET_MAX) { free(list);return -EIO; }
    static const char *const states[]={"CLOSED","LISTENING","CONNECTING","ESTABLISHED","CLOSE_WAIT"};
    term_write(t,_("Proto Local Address           Foreign Address         State         PID\n"));
    for(unsigned i=0;i<list->count;i++) {
        struct ciuki_net_socket_info *s=&list->sockets[i];
        if(s->type!=SOCK_STREAM && s->type!=SOCK_DGRAM)continue;
        if(!o->all && (s->type!=SOCK_STREAM || (s->state!=CIUKI_NET_SOCKET_CONNECTED && s->state!=CIUKI_NET_SOCKET_CLOSE_WAIT)))continue;
        if(o->protocol && o->protocol!=(s->type==SOCK_STREAM?IPPROTO_TCP:IPPROTO_UDP))continue;
        char local[254],peer[254],le[272],pe[272];ip_text(local,s->local_address);ip_text(peer,s->peer_address);
        if(!o->numeric) { if(ciuki_hosts_reverse4(s->local_address,local,sizeof(local)))ip_text(local,s->local_address);if(ciuki_hosts_reverse4(s->peer_address,peer,sizeof(peer)))ip_text(peer,s->peer_address); }
        char lp[8],pp[8];unsigned proto=s->type==SOCK_STREAM?IPPROTO_TCP:IPPROTO_UDP;
        if(o->numeric) { snprintf(lp,sizeof(lp),"%u",ntohs(s->local_port));snprintf(pp,sizeof(pp),"%u",ntohs(s->peer_port)); }
        snprintf(le,sizeof(le),"%s:%s",local,o->numeric?lp:service_port(ntohs(s->local_port),proto,lp));
        snprintf(pe,sizeof(pe),"%s:%s",peer,o->numeric?pp:service_port(ntohs(s->peer_port),proto,pp));
        term_printf(t,"%-5s %-23s %-23s %-13s %u\n",s->type==SOCK_STREAM?"TCP":"UDP",le,pe,
            s->type==SOCK_STREAM && s->state<=CIUKI_NET_SOCKET_CLOSE_WAIT?states[s->state]:"",s->pid);
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->quit) { free(list);return -EINTR; }
    }
    free(list);return 0;
}
static int netstat(struct terminal *t,int argc,char **argv)
{
    struct netstat_options o;int e=netstat_options(argc,argv,&o);if(e)return e;
    do {
        e=netstat_once(t,&o);if(e || !o.interval)return e;
        uint64_t end=milliseconds()+o.interval*1000;
        while(milliseconds()<end) {
            if(t->host.pump)t->host.pump(t->host.ctx);
            if(t->interrupted || t->quit)return -EINTR;
            struct timespec delay={.tv_nsec=10000000};nanosleep(&delay,NULL);
        }
    } while(1);
}
static int probe(struct terminal *t,int fd,const struct sockaddr_in *target,unsigned id,unsigned sequence,unsigned ttl,unsigned wait)
{
    int hop=(int)ttl;
    if(setsockopt(fd,IPPROTO_IP,IP_TTL,&hop,sizeof(hop)))return -errno;
    uint8_t packet[40]={8,0,0,0,(uint8_t)(id>>8),(uint8_t)id,(uint8_t)(sequence>>8),(uint8_t)sequence};
    memcpy(packet+8,"CiukiOS classic computing",25); /* l10n-ignore */
    uint16_t checksum=term_icmp_checksum(packet,sizeof(packet));packet[2]=(uint8_t)(checksum>>8);packet[3]=(uint8_t)checksum;
    uint64_t start=milliseconds(),end=start+wait;
    if(sendto(fd,packet,sizeof(packet),0,(const void *)target,sizeof(*target))<0)return -errno;
    while(milliseconds()<end) {
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->quit)return -EINTR;
        struct pollfd p={fd,POLLIN,0};int r=poll(&p,1,10);
        if(r<0) { if(errno==EINTR)continue;return -errno; }
        if(!r)continue;
        uint8_t received[1536];struct sockaddr_in source;socklen_t bytes=sizeof(source);
        int n=(int)recvfrom(fd,received,sizeof(received),MSG_DONTWAIT,(void *)&source,&bytes);
        if(n<0) { if(errno==EAGAIN || errno==EINTR)continue;return -errno; }
        int match=term_icmp_match(received,(size_t)n,id,sequence,target->sin_addr.s_addr);
        if(!match)continue;
        char ip[16];ip_text(ip,source.sin_addr.s_addr);
        if(match==3)term_printf(t,_("%s  %llu ms (destination unreachable)"),ip,(unsigned long long)(milliseconds()-start));
        else term_printf(t,"%s  %llu ms",ip,(unsigned long long)(milliseconds()-start));
        return match;
    }
    term_write(t,"*");return 0;
}
/* fx-bc-acc1 TM-3: NET TIME \\computer [/SET] [/YES] (Windows 98 NET.EXE; nettime.c has the protocol). The
 * computer is a host name or an address; the SMB server's clock is read from its negotiate response on TCP 445.
 * /SET without /YES only asks, as this terminal has no confirmation prompt: repeat the command with /YES. */
static int net_time(struct terminal *t,int argc,char **argv)
{
    const char *server=0;int set=0,yes=0;
    for(int i=2;i<argc;i++) {
        if(!strcasecmp(argv[i],"/SET"))set=1;
        else if(!strcasecmp(argv[i],"/YES") || !strcasecmp(argv[i],"/Y"))yes=1;
        else if(argv[i][0]=='\\' && argv[i][1]=='\\' && argv[i][2] && !server)server=argv[i]+2;
        else return -EINVAL;
    }
    if(!server) { term_write(t,_("Type NET TIME \\\\computer [/SET] [/YES]; CiukiOS reads the time of an SMB server.\n"));return -EINVAL; }
    struct ciuki_resolve_query query;
    if(ciuki_resolve4_begin(server,&query))return -errno;
    while(query.status==4) {
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->quit) { query.action=CIUKI_RESOLVE_CANCEL;(void)ciuki_resolve4_query(&query);return -EINTR; }
        query.action=CIUKI_RESOLVE_POLL;
        if(ciuki_resolve4_query(&query))return -errno;
        if(query.status==4) { struct timespec delay={.tv_nsec=10000000};nanosleep(&delay,NULL); }
    }
    if(query.status) { term_printf(t,_("Could not locate a time-server: %s was not found.\n"),server);return -EHOSTUNREACH; }
    struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons(445),.sin_addr={.s_addr=query.address}};
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);if(fd<0)return -errno;
    uint8_t buffer[512];size_t have=0,want=0;int e=0;
    uint64_t end=milliseconds()+5000;
    if(connect(fd,(const void *)&to,sizeof(to)) && errno!=EINPROGRESS)e=-errno;
    size_t length=nettime_request(buffer,sizeof(buffer)),sent=0;
    while(!e) {
        if(milliseconds()>end) { e=-ETIMEDOUT;break; }
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->quit) { e=-EINTR;break; }
        struct pollfd pf={fd,(short)(sent<length?POLLOUT:POLLIN),0};
        int r=poll(&pf,1,10);if(r<0) { if(errno==EINTR)continue;e=-errno;break; }
        if(!r)continue;
        if(pf.revents&(POLLERR|POLLHUP) && !(pf.revents&POLLIN)) { e=-ECONNREFUSED;break; }
        if(sent<length) { ssize_t n=send(fd,buffer+sent,length-sent,0);if(n<0) { if(errno==EAGAIN)continue;e=-errno;break; }sent+=(size_t)n;if(sent==length)have=0;continue; }
        ssize_t n=recv(fd,buffer+have,sizeof(buffer)-have,0);
        if(n<0) { if(errno==EAGAIN || errno==EINTR)continue;e=-errno;break; }
        if(!n) { e=-ECONNRESET;break; }
        have+=(size_t)n;want=nettime_frame_length(buffer,have);
        if(want && (want>sizeof(buffer) || have>=want))break;
    }
    close(fd);
    struct nettime tm={0};
    if(!e && (!want || want>sizeof(buffer) || nettime_parse(buffer,want,&tm)))e=-EPROTO;
    if(e) { term_printf(t,_("Could not read the time of \\\\%s: %s.\n"),server,ciuki_strerror(-e));return e; }
    time_t when=(time_t)tm.utc_seconds;struct tm local;char text[64]="?";
    if(localtime_r(&when,&local))strftime(text,sizeof(text),"%x %X",&local);
    term_printf(t,_("Current time at \\\\%s is %s\n"),server,text);
    if(!set)return 0;
    if(!yes) { term_printf(t,_("Do you want to set the local computer's time to match the time at \\\\%s? Repeat the command with /YES to set it.\n"),server);return 0; }
    struct ciuki_time_zone q;memset(&q,0,sizeof(q));q.utc_seconds=tm.utc_seconds;q.milliseconds=tm.milliseconds;
    if(ciuki_time_zone(&q,CIUKI_TIME_SET_UTC)) {
        e=-errno;term_printf(t,errno==EPERM?_("Only administrators can set the computer's clock.\n"):_("The clock could not be set: %s.\n"),ciuki_strerror(-e));return e;
    }
    term_write(t,_("The command completed successfully.\n"));
    return 0;
}
/* fx-bc-net7 (NW-6): NBTSTAT -R purges the NetBIOS remote name cache and
 * preloads the LMHOSTS #PRE entries (Windows 98 NBTSTAT, RK appendix F). */
static int nbtstat(struct terminal *t,int argc,char **argv)
{
    if(argc!=2 || strcmp(argv[1],"-R")) {
        term_printf(t,"%s",_("Usage: NBTSTAT -R   Purges and reloads the remote cache name table (LMHOSTS #PRE entries)."));
        return argc==1 ? 0 : -EINVAL;
    }
    unsigned loaded=0;
    if(ciuki_netbios_preload(&loaded))return errno==EACCES ? -EACCES : -errno;
    term_printf(t,"%s",_("Successful purge and preload of the NBT Remote Cache Name Table."));
    return 0;
}
int term_network_command(struct terminal *t,int argc,char **argv)
{
    if(!strcasecmp(argv[0],"FTP") || !strcasecmp(argv[0],"TELNET") || !strcasecmp(argv[0],"POP3") || !strcasecmp(argv[0],"SMTP") || !strcasecmp(argv[0],"NEWS"))
        return term_internet_command(t,argc,argv);
    if(!strcasecmp(argv[0],"NET"))return argc>1 && !strcasecmp(argv[1],"TIME") ? net_time(t,argc,argv) : argc>1 && !strcasecmp(argv[1],"LOGON") ? net_logon(t,argc,argv) : net_use(t,argc,argv);
    if(!strcasecmp(argv[0],"IPCONFIG"))return config(t,argc,argv,0);
    if(!strcasecmp(argv[0],"NETSTAT"))return netstat(t,argc,argv);
    if(!strcasecmp(argv[0],"NBTSTAT"))return nbtstat(t,argc,argv);
    int trace=!strcasecmp(argv[0],"TRACERT");
    const char *name=NULL;unsigned count=4,wait=1000,hops=30;
    for(int i=1;i<argc;i++) {
        if(!strcasecmp(argv[i],"-d") && trace)continue;
        if((!strcasecmp(argv[i],"-n") && !trace) || !strcasecmp(argv[i],"-w") || (!strcasecmp(argv[i],"-h") && trace)) {
            char option=argv[i][1];if(++i==argc)return -EINVAL;
            char *end;unsigned long n=strtoul(argv[i],&end,10);if(!*argv[i] || *end || !n)return -EINVAL;
            if(option=='w' || option=='W') { if(n>60000)return -EINVAL;wait=(unsigned)n; }
            else if(trace) { if(n>255)return -EINVAL;hops=(unsigned)n; }
            else { if(n>100)return -EINVAL;count=(unsigned)n; }
        } else if(!name && argv[i][0]!='-')name=argv[i];else return -EINVAL;
    }
    if(!name)return -EINVAL;
    struct ciuki_resolve_query query;
    if(ciuki_resolve4_begin(name,&query))return -errno;
    while(query.status==4) {
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->quit) {
            query.action=CIUKI_RESOLVE_CANCEL;(void)ciuki_resolve4_query(&query);return -EINTR;
        }
        query.action=CIUKI_RESOLVE_POLL;
        if(ciuki_resolve4_query(&query))return -errno;
        if(query.status==4) { struct timespec delay={.tv_nsec=10000000};nanosleep(&delay,NULL); }
    }
    if(query.status) { term_printf(t,_("Cannot resolve %s: DNS lookup failed.\n"),name);return -EINVAL; }
    struct sockaddr_in target={.sin_family=AF_INET,.sin_addr={.s_addr=query.address}};
    int r;
    int fd=socket(AF_INET,SOCK_RAW|SOCK_NONBLOCK,IPPROTO_ICMP);if(fd<0)return -errno;
    unsigned id=(unsigned)getpid()&65535,sequence=0,received=0;
    char ip[16];ip_text(ip,target.sin_addr.s_addr);term_printf(t,trace?_("Tracing route to %s [%s]\n"):_("Pinging %s [%s]\n"),name,ip);
    for(unsigned hop=1;hop<=(trace?hops:count);hop++) {
        if(trace)term_printf(t,"%2u  ",hop);
        int reached=0;
        for(unsigned j=0;j<(trace?3u:1u);j++) {
            r=probe(t,fd,&target,id,++sequence,trace?hop:128,wait);
            term_write(t,j==2 || !trace?"\n":"  ");
            if(r<0)goto done;
            if(r==1) { received++;reached=1; }
            if(r==3) { reached=1; }
        }
        if(trace && reached)break;
    }
    if(!trace)term_printf(t,_("Packets: Sent = %u, Received = %u, Lost = %u\n"),count,received,count-received);
    r=0;
done:
    close(fd);return r;
}
