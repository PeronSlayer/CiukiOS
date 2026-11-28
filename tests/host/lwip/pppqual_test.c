/* fx-pppqual: the CiukiOS endpoint for the independent-peer qualification.
 * The production Dial-Up provider (src/kernel/net/lwip/dialup.c, serial
 * slot and PPTP tunnel slot through pptp.c) on the pinned lwIP 2.2.1 stack,
 * driven by line commands from tests/host/lwip/test_pppqual.py, which runs
 * the host distribution's pppd/chat/pptpd as the peer in a private user +
 * network namespace. The serial COM port is a pty master (the peer's pppd
 * opens the slave); the LAN of the PPTP case is a TUN device.
 *
 * Commands (one per line, each answered by lines ending in DONE or ERR):
 *   connect <flags> <port> <user|-> <password|-> <phone|->
 *   wait <state> <ms>         state 0..4 (OFFLINE..FAILED), prints STATE
 *   tcp <ipv4> <port> <bytes> outbound TCP echo check through the link
 *   disconnect | drop | status | stats | quit
 * stats prints lwIP's IP/TCP checksum and drop counters and TCP
 * retransmissions (fx-pppqual round 2: a VJ header rebuilt wrongly by
 * either side shows up as a checksum error at the receiver).
 * A TCP echo service listens on port 7 for the peer's inbound checks.
 * PPPQUAL_TRACE=1 prints every serial transfer on stderr (diagnosis).
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <ciuki/com.h>
#include <ciuki/security.h>
#include <ciuki/boot_buffers.h>   /* lwip_buffers_reserve (fx-bootmap3) */
#include "lwip/tcpip.h"
#include "lwip/api.h"
#include "lwip/netif.h"
#include "lwip/ip4.h"
#include "lwip/stats.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include "../../../src/kernel/net/lwip/dialup.h"
int line_io(int,void *,unsigned,int);void line_nonblock(int);int tun_open(const char *);int tun_read(int,void *,unsigned,int);
int tun_write(int,const void *,unsigned);void quit_now(int);int command_line(char *,unsigned);void say(const char *);

int entropy_get(void *p,size_t n) {return getrandom(p,n,0)!=(ssize_t)n ? -EAGAIN : 0;}
struct security_subject {struct ciuki_credential c;int refs;bool live;};
static struct security_subject owner={.c={.uid=10,.session_id=4},.live=true};
int security_subject_get(struct security_subject *s) {if(!s->live)return -EACCES;__atomic_add_fetch(&s->refs,1,__ATOMIC_SEQ_CST);return 0;}
void security_subject_put(struct security_subject *s) {__atomic_sub_fetch(&s->refs,1,__ATOMIC_SEQ_CST);}
bool security_subject_live(const struct security_subject *s) {return s && s->live;}
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) {return s ? &s->c : NULL;}
void ciuki_stack_dhcp_dns(struct netif *n,unsigned i,uint32_t a) {(void)n;(void)i;(void)a;}
void ciuki_dns_servers_changed(void) {}
void ciuki_stack_dhcp_begin(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_commit(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_option(struct netif *n,unsigned t,unsigned o,unsigned l,const struct pbuf *p,unsigned a) {(void)n;(void)t;(void)o;(void)l;(void)p;(void)a;}

/* ---- the COM port: a pty master */
static int line=-1,trace;static uint32_t lease;static unsigned leases,dtr_drops,carrier_lost;
int com_lease_open(unsigned i,unsigned kind,uint32_t id,uint32_t *g,const char **reason)
{(void)i;(void)id;(void)reason;if(kind!=CIUKI_COM_OWNER_NATIVE || line<0)return -ENODEV;if(lease)return -EBUSY;*g=lease=++leases;return 0;}
void com_close(unsigned i,uint32_t g) {(void)i;if(g==lease)lease=0;}
int com_control(unsigned i,uint32_t g,uint32_t op,void *v,unsigned size,bool write)
{
    (void)i;(void)size;(void)write;if(g!=lease)return -EINVAL;
    if(op==COM_GET_STATUS) {struct ciuki_com_status *s=v;s->modem=carrier_lost ? 0 : 0x80;s->errors=0;}
    else if(op==COM_SET_MODEM && !((struct ciuki_com_modem *)v)->outputs)dtr_drops++;
    return 0;
}
int com_transfer(unsigned i,uint32_t g,void *bytes,unsigned n,bool write)
{
    (void)i;if(g!=lease)return -EINVAL;
    int r=line_io(line,bytes,n,write);
    if(trace && r==-2)fprintf(stderr,"%s error\n",write ? "TX" : "RX");
    if(trace && r>0) {fprintf(stderr,"%s %d:",write ? "TX" : "RX",r);for(int j=0;j<r && j<48;j++)fprintf(stderr," %02x",((uint8_t *)bytes)[j]);fputc('\n',stderr);}
    if(r==-2) {carrier_lost=1;return write ? -EIO : -EAGAIN;}
    return r==-1 ? -EAGAIN : r;
}

/* ---- the LAN of the PPTP case: raw IPv4 over a TUN device */
static struct netif lan;static int lan_fd=-1;
static err_t lan_output(struct netif *n,struct pbuf *p,const ip4_addr_t *next)
{
    (void)n;(void)next;uint8_t b[2048];unsigned len=p->tot_len;
    if(len>sizeof(b) || pbuf_copy_partial(p,b,(u16_t)len,0)!=len)return ERR_BUF;
    return tun_write(lan_fd,b,len) ? ERR_IF : ERR_OK;
}
static err_t lan_init(struct netif *n) {n->output=lan_output;n->mtu=1500;n->flags=NETIF_FLAG_LINK_UP;n->name[0]='l';n->name[1]='n';return ERR_OK;}
static uint32_t lan_address,lan_gateway;
static void lan_setup(void *unused)
{
    (void)unused;ip4_addr_t a,m,g;ip4_addr_set_u32(&a,lan_address);ip4_addr_set_u32(&m,PP_HTONL(0xffffff00u));ip4_addr_set_u32(&g,lan_gateway);
    netif_add(&lan,&a,&m,&g,NULL,lan_init,tcpip_input);netif_set_default(&lan);netif_set_up(&lan);
}
static void lan_reader(void *unused)
{
    (void)unused;
    for(;;) {
        uint8_t b[2048];int n=tun_read(lan_fd,b,sizeof(b),200);if(n<=0)continue;
        struct pbuf *p=pbuf_alloc(PBUF_RAW,(u16_t)n,PBUF_RAM);if(!p)continue;
        pbuf_take(p,b,(u16_t)n);if(lan.input(p,&lan)!=ERR_OK)pbuf_free(p);
    }
}

/* ---- TCP echo service on port 7 for the peer's inbound checks */
static void echo_service(void *unused)
{
    (void)unused;struct netconn *l=netconn_new(NETCONN_TCP);
    if(!l || netconn_bind(l,IP4_ADDR_ANY,7)!=ERR_OK || netconn_listen(l)!=ERR_OK) {say("ECHO-SERVICE failed");return;}
    for(;;) {
        struct netconn *c;if(netconn_accept(l,&c)!=ERR_OK)continue;
        struct netbuf *in;unsigned total=0;
        while(netconn_recv(c,&in)==ERR_OK) {
            do {void *d;u16_t n;netbuf_data(in,&d,&n);if(netconn_write(c,d,n,NETCONN_COPY)!=ERR_OK)break;total+=n;}while(netbuf_next(in)>=0);
            netbuf_delete(in);
        }
        char m[64];snprintf(m,sizeof(m),"INBOUND-TCP %u",total);say(m);
        netconn_close(c);netconn_delete(c);
    }
}

static sys_sem_t initialized;
static void ready(void *unused) {(void)unused;sys_sem_signal(&initialized);}
static struct ciuki_dialup get(uint32_t vpn)
{struct ciuki_dialup r={.version=1,.size=sizeof(r),.flags=vpn};int e=net_dialup_control(CIUKI_DUN_GET,&r,&owner);if(e)fprintf(stderr,"GET %d\n",e);return r;}
static uint32_t vpn_flag;
static void print_state(const char *tag,const struct ciuki_dialup *r)
{
    char m[256];const uint8_t *a=(const uint8_t *)&r->address,*p=(const uint8_t *)&r->peer,*d0=(const uint8_t *)&r->dns[0],*d1=(const uint8_t *)&r->dns[1];
    snprintf(m,sizeof(m),"%s state=%u error=%d address=%u.%u.%u.%u peer=%u.%u.%u.%u dns=%u.%u.%u.%u,%u.%u.%u.%u rx=%u tx=%u dtr_drops=%u",tag,r->state,r->error,
             a[0],a[1],a[2],a[3],p[0],p[1],p[2],p[3],d0[0],d0[1],d0[2],d0[3],d1[0],d1[1],d1[2],d1[3],r->received,r->transmitted,dtr_drops);
    say(m);
}
static uint8_t pattern(unsigned i) {return (uint8_t)(i*131u+(i>>7)+0x5a);}
static int tcp_check(const char *ip,unsigned port,unsigned bytes)
{
    ip4_addr_t a;if(!ip4addr_aton(ip,&a))return -EINVAL;ip_addr_t peer;ip_addr_copy_from_ip4(peer,a);
    struct netconn *c=netconn_new(NETCONN_TCP);if(!c)return -ENOMEM;
    err_t e=netconn_connect(c,&peer,(u16_t)port);
    if(e!=ERR_OK) {netconn_delete(c);return -ECONNREFUSED;}
    netconn_set_nonblocking(c,1);
    static uint8_t out[65536],in[65536];if(bytes>sizeof(out))bytes=sizeof(out);
    for(unsigned i=0;i<bytes;i++)out[i]=pattern(i);
    unsigned sent=0,got=0;int result=0;
    while(sent<bytes) {
        unsigned n=bytes-sent;if(n>4096)n=4096;
        size_t wrote=0;e=netconn_write_partly(c,out+sent,n,NETCONN_COPY,&wrote);
        if(e!=ERR_OK && e!=ERR_WOULDBLOCK) {result=-EIO;break;}
        sent+=(unsigned)wrote;
        uint64_t end=cu_now()+20000;
        while(got<sent) {
            struct netbuf *b;e=netconn_recv(c,&b);
            if(e==ERR_WOULDBLOCK) {if(cu_now()>end) {result=-ETIMEDOUT;break;}cu_sleep(2);continue;}
            if(e!=ERR_OK) {result=-ECONNRESET;break;}
            unsigned l=netbuf_len(b);if(got+l>sizeof(in)) {netbuf_delete(b);result=-EPROTO;break;}
            netbuf_copy(b,in+got,(u16_t)l);netbuf_delete(b);got+=l;
        }
        if(result)break;
    }
    if(!result && (got!=bytes || memcmp(in,out,bytes)))result=-EPROTO;
    netconn_close(c);netconn_delete(c);
    return result;
}
/* arch/cc.h maps atoi to lwIP's octet parser: numbers use strtoul. */
static unsigned num(const char *s) {return (unsigned)strtoul(s,NULL,0);}
static const char *arg(char *s) {return strcmp(s,"-") ? s : "";}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);trace=getenv("PPPQUAL_TRACE")!=NULL;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--line") && i+1<argc) {line=(int)num(argv[++i]);line_nonblock(line);}
        else if(!strcmp(argv[i],"--lan") && i+3<argc) {
            lan_fd=tun_open(argv[++i]);if(lan_fd<0) {say("ERR tun");return 2;}
            ip4_addr_t a,g;ip4addr_aton(argv[++i],&a);ip4addr_aton(argv[++i],&g);lan_address=ip4_addr_get_u32(&a);lan_gateway=ip4_addr_get_u32(&g);
            vpn_flag=CIUKI_DUN_VPN;
        }
    }
    /* fx-bootmap3: kmain reserves the lwIP pools and sync backing before any semaphore or the workspace. */
    assert(!lwip_buffers_reserve());
    assert(sys_sem_new(&initialized,0)==ERR_OK);assert(!cu_workspace_init());tcpip_init(ready,NULL);
    assert(sys_arch_sem_wait(&initialized,2000)!=SYS_ARCH_TIMEOUT);sys_sem_free(&initialized);assert(!net_dialup_init());
    if(lan_fd>=0) {assert(tcpip_callback_wait(lan_setup,NULL)==ERR_OK);sys_thread_new("lan",lan_reader,NULL,16384,0);}
    sys_thread_new("echo",echo_service,NULL,16384,0);
    say("STARTED");
    char cmd[512];
    while(command_line(cmd,sizeof(cmd))) {
        char *words[8]={0};unsigned n=0;
        for(char *t=strtok(cmd," ");t && n<8;t=strtok(NULL," "))words[n++]=t;
        if(!n)continue;
        if(!strcmp(words[0],"connect") && n==6) {
            struct ciuki_dialup r=get(vpn_flag);r.flags=(uint32_t)strtoul(words[1],NULL,0)|vpn_flag;r.port=(uint32_t)num(words[2]);r.baud=57600;
            snprintf(r.user,sizeof(r.user),"%s",arg(words[3]));snprintf(r.password,sizeof(r.password),"%s",arg(words[4]));snprintf(r.phone,sizeof(r.phone),"%s",arg(words[5]));
            int e=net_dialup_control(CIUKI_DUN_CONNECT,&r,&owner);
            if(r.password[0]) {say("ERR password returned");continue;}
            char m[64];snprintf(m,sizeof(m),e ? "ERR connect %d" : "DONE connect",e);say(m);
        } else if(!strcmp(words[0],"wait") && n==3) {
            unsigned want=(unsigned)num(words[1]);uint64_t end=cu_now()+(uint64_t)num(words[2]);struct ciuki_dialup r;bool ok=false;
            do {
                r=get(vpn_flag);
                if(r.state==want && (want==CIUKI_DUN_CONNECTED ? r.address!=0 : want==CIUKI_DUN_DIALING ? r.address==0 : !net_dialup_busy())) {ok=true;break;}
                /* A terminal state other than the wanted one ends the wait early. */
                if((r.state==CIUKI_DUN_FAILED || r.state==CIUKI_DUN_OFFLINE) && want!=r.state && !net_dialup_busy())break;
                cu_sleep(10);
            }while(cu_now()<end);
            print_state("STATE",&r);say(ok ? "DONE wait" : "ERR wait");
        } else if(!strcmp(words[0],"tcp") && n==4) {
            int e=tcp_check(words[1],(unsigned)num(words[2]),num(words[3]));
            char m[64];if(e)snprintf(m,sizeof(m),"ERR tcp %d",e);else snprintf(m,sizeof(m),"DONE tcp %s",words[3]);say(m);
        } else if(!strcmp(words[0],"disconnect") || !strcmp(words[0],"drop")) {
            struct ciuki_dialup r=get(vpn_flag);if(!strcmp(words[0],"drop"))r.flags|=CIUKI_DUN_CALLER;
            int e=net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner);char m[64];
            if(e)snprintf(m,sizeof(m),"ERR %s %d",words[0],e);else snprintf(m,sizeof(m),"DONE %s",words[0]);say(m);
        } else if(!strcmp(words[0],"status")) {struct ciuki_dialup r=get(vpn_flag);print_state("STATE",&r);say("DONE status");}
        else if(!strcmp(words[0],"stats")) {
            char m[200];
            snprintf(m,sizeof(m),"STATS ip_chkerr=%u ip_drop=%u tcp_chkerr=%u tcp_drop=%u tcp_rexmit=%u",(unsigned)lwip_stats.ip.chkerr,
                     (unsigned)lwip_stats.ip.drop,(unsigned)lwip_stats.tcp.chkerr,(unsigned)lwip_stats.tcp.drop,(unsigned)lwip_stats.mib2.tcpretranssegs);
            say(m);say("DONE stats");
        }
        else if(!strcmp(words[0],"quit")) {say("DONE quit");break;}
        else say("ERR command");
    }
    fflush(stdout);quit_now(0);return 0;
}
