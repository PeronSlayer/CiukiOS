/* Direct Cable Connection over a virtual null-modem cable: two processes,
 * each with the pinned lwIP stack and the production serial Dial-Up slot
 * (src/kernel/net/lwip/dialup.c), joined by a socketpair. The host is the
 * PPP server (CIUKI_DUN_CABLE_HOST), the guest the client
 * (CIUKI_DUN_CABLE_GUEST). Checks the Windows CLIENT/CLIENTSERVER exchange,
 * password authentication with any guest user name, 169.254.55.1/.2, no
 * default-route or DNS change, an RFC 1002 node-status query answered by
 * the production netshare responder and parsed by the production DCC model,
 * and an RFC 1002 session on TCP 139 across the cable.
 * Run through tests/host/lwip/dcc_run.py with nice -n 19.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <ciuki/com.h>
#include <ciuki/security.h>
#include "lwip/tcpip.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include "lwip/dns.h"
#include "lwip/api.h"
#include "../../../src/kernel/net/lwip/dialup.h"
#include "../../../apps/netshare/share.h"
#include "../../../apps/accessories/dcc.h"
#include <ciuki/boot_buffers.h>   /* lwip_buffers_reserve (fx-bootmap3) */
int ns_nb_reply(const struct ns_config *, uint32_t, int, const uint8_t *, size_t, uint8_t *, size_t);
int cable_pair(int[2]);int cable_fork(void);void cable_exit(int);void cable_close(int);int cable_wait(int);int cable_pid(void);int cable_io(int,void *,unsigned,int);
void ns_defaults(struct ns_config *);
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

/* ---- the COM port of this process: one end of the null-modem cable */
static int cable=-1;static uint32_t lease;static unsigned leases;
static char first_written[16];static unsigned written_count;
int com_lease_open(unsigned i,unsigned kind,uint32_t id,uint32_t *g,const char **reason)
{(void)id;(void)reason;assert(i==1 && kind==CIUKI_COM_OWNER_NATIVE);if(lease)return -EBUSY;*g=lease=++leases;return 0;}
void com_close(unsigned i,uint32_t g) {(void)i;assert(g==lease);lease=0;}
int com_control(unsigned i,uint32_t g,uint32_t op,void *v,unsigned size,bool write)
{
    (void)i;(void)size;(void)write;assert(g==lease);
    if(op==COM_SET_LINE)assert(((struct ciuki_com_line *)v)->data_bits==8 && ((struct ciuki_com_line *)v)->baud==115200);
    else if(op==COM_GET_STATUS) {struct ciuki_com_status *s=v;s->modem=0x80;s->errors=0;}
    else assert(op==COM_SET_MODEM);
    return 0;
}
int com_transfer(unsigned i,uint32_t g,void *bytes,unsigned n,bool write)
{
    (void)i;assert(g==lease);
    if(write && n>5)n=5;          /* fragmented UART writes */
    if(!write && n>3)n=3;         /* and reads */
    int r=cable_io(cable,bytes,n,write);
    if(r==-1)return -EAGAIN;
    if(r<0)return -EIO;
    if(write)for(int k=0;k<r && written_count<sizeof(first_written)-1;k++)first_written[written_count++]=((char *)bytes)[k];
    return (int)r;
}
static sys_sem_t initialized;
static void ready(void *unused) {(void)unused;sys_sem_signal(&initialized);}
static void start_stack(void)
{assert(!lwip_buffers_reserve()); /* fx-bootmap3: kmain's lwIP pools/sync backing first */ assert(sys_sem_new(&initialized,0)==ERR_OK);assert(!cu_workspace_init());tcpip_init(ready,NULL);assert(sys_arch_sem_wait(&initialized,2000)!=SYS_ARCH_TIMEOUT);sys_sem_free(&initialized);assert(!net_dialup_init());}
static struct ciuki_dialup get(void) {struct ciuki_dialup r={.version=1,.size=sizeof(r)};assert(!net_dialup_control(CIUKI_DUN_GET,&r,&owner));assert(!r.password[0]);return r;}
static struct ciuki_dialup wait_for(unsigned want,unsigned ms)
{
    uint64_t end=cu_now()+ms;struct ciuki_dialup r;
    do {r=get();if(r.state==want && (want==CIUKI_DUN_CONNECTED || !net_dialup_busy()))return r;
        if(r.state==CIUKI_DUN_FAILED && want!=CIUKI_DUN_FAILED && !net_dialup_busy())break;cu_sleep(5);}while(cu_now()<end);
    fprintf(stderr,"%d: state %u wanted %u error %d written %.12s\n",cable_pid(),r.state,want,r.error,first_written);assert(0);return r;
}
static void connect_role(uint32_t flags,const char *user,const char *password)
{
    struct ciuki_dialup r=get();r.port=1;r.baud=115200;r.flags=flags;snprintf(r.user,sizeof(r.user),"%s",user);snprintf(r.password,sizeof(r.password),"%s",password);
    assert(!net_dialup_control(CIUKI_DUN_CONNECT,&r,&owner));assert(!r.password[0]);
}
static struct netif *default_netif;static uint32_t dns0;
static void observe(void *unused) {(void)unused;default_netif=netif_default;dns0=ip4_addr_get_u32(ip_2_ip4(dns_getserver(0)));}
static void preset_dns(void *unused) {(void)unused;ip_addr_t a;ip_addr_set_ip4_u32(&a,PP_HTONL(0xc0000235u));dns_setserver(0,&a);}

/* ---- host: File and Printer Sharing endpoints across the cable */
static int host(const char *password,int expect_error)
{
    start_stack();assert(tcpip_callback_wait(preset_dns,NULL)==ERR_OK);
    struct netconn *names=netconn_new(NETCONN_UDP),*session=netconn_new(NETCONN_TCP);assert(names && session);
    assert(netconn_bind(names,IP4_ADDR_ANY,137)==ERR_OK && netconn_bind(session,IP4_ADDR_ANY,139)==ERR_OK && netconn_listen(session)==ERR_OK);
    connect_role(CIUKI_DUN_CABLE_HOST,"",password);
    if(expect_error) {
        struct ciuki_dialup r=wait_for(CIUKI_DUN_FAILED,20000);assert(r.error==expect_error);
        netconn_delete(names);netconn_delete(session);
        printf("PASS dcc host: refused guest password\n");return 0;
    }
    struct ciuki_dialup r=wait_for(CIUKI_DUN_CONNECTED,20000);
    assert(r.address==PP_HTONL(0xa9fe3701u) && r.peer==PP_HTONL(0xa9fe3702u) && !memcmp(first_written,"CLIENTSERVER",12));
    assert(tcpip_callback_wait(observe,NULL)==ERR_OK);assert(!default_netif && dns0==PP_HTONL(0xc0000235u));
    /* Node status for the guest's "View Host" name lookup. */
    static struct ns_config shared;struct ns_config *config=&shared;ns_defaults(config);strcpy(config->computer,"CIUKIHOST");config->files=1;
    struct netbuf *in;assert(netconn_recv(names,&in)==ERR_OK);
    uint8_t q[64],reply[600];u16_t n=netbuf_copy(in,q,sizeof(q));assert(n==50 && ip4_addr_get_u32(ip_2_ip4(netbuf_fromaddr(in)))==PP_HTONL(0xa9fe3702u));
    ip_addr_t from=*netbuf_fromaddr(in);u16_t port=netbuf_fromport(in);netbuf_delete(in);
    int bytes=ns_nb_reply(config,0,0,q,n,reply,sizeof(reply));assert(bytes>0);
    struct netbuf *out=netbuf_new();assert(out && netbuf_ref(out,reply,(u16_t)bytes)==ERR_OK && netconn_sendto(names,out,&from,port)==ERR_OK);netbuf_delete(out);
    /* RFC 1002 session request on 139, positive response. */
    struct netconn *client;assert(netconn_accept(session,&client)==ERR_OK);
    uint8_t request[72];unsigned have=0;
    while(have<72) {assert(netconn_recv(client,&in)==ERR_OK);have+=netbuf_copy(in,request+have,(u16_t)(sizeof(request)-have));netbuf_delete(in);}
    assert(request[0]==0x81 && request[3]==68);
    char called[17];assert(!ns_nb_decode(request+4,68,called) && !memcmp(called,"*SMBSERVER",10));
    static const uint8_t positive[4]={0x82,0,0,0};assert(netconn_write(client,positive,4,NETCONN_COPY)==ERR_OK);
    netconn_close(client);netconn_delete(client);
    /* The guest hangs up: a normal end of the host session. */
    r=wait_for(CIUKI_DUN_OFFLINE,20000);assert(!r.error && !owner.refs);
    netconn_delete(names);netconn_delete(session);
    printf("PASS dcc host: CLIENTSERVER, PPP server 169.254.55.1/.2, node status, RFC 1002 session, normal hang-up\n");
    return 0;
}
static int guest(const char *password,int expect_error)
{
    start_stack();assert(tcpip_callback_wait(preset_dns,NULL)==ERR_OK);
    connect_role(CIUKI_DUN_CABLE_GUEST,"visitor",password);
    if(expect_error) {struct ciuki_dialup r=wait_for(CIUKI_DUN_FAILED,20000);assert(r.error==expect_error && !memcmp(first_written,"CLIENT",6));printf("PASS dcc guest: wrong host password refused\n");return 0;}
    struct ciuki_dialup r=wait_for(CIUKI_DUN_CONNECTED,20000);
    assert(!memcmp(first_written,"CLIENT",6) && r.address==PP_HTONL(0xa9fe3702u) && r.peer==PP_HTONL(0xa9fe3701u));
    assert(tcpip_callback_wait(observe,NULL)==ERR_OK);assert(!default_netif && dns0==PP_HTONL(0xc0000235u));
    /* Name the host as the Direct Cable Connection window does. */
    struct netconn *u=netconn_new(NETCONN_UDP);assert(u);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,r.peer);
    uint8_t q[50];dcc_nbstat_query(q,0x5151);struct netbuf *b=netbuf_new();
    assert(b && netbuf_ref(b,q,50)==ERR_OK && netconn_sendto(u,b,&peer,137)==ERR_OK);netbuf_delete(b);
    struct netbuf *in;assert(netconn_recv(u,&in)==ERR_OK);uint8_t reply[600];u16_t n=netbuf_copy(in,reply,sizeof(reply));netbuf_delete(in);netconn_delete(u);
    char name[16];assert(!dcc_nbstat_parse(reply,n,0x5151,name) && !strcmp(name,"CIUKIHOST"));
    char unc[32];assert(!dcc_host_path(r.peer,unc,sizeof(unc)) && !strcmp(unc,"\\\\169.254.55.1"));
    /* The SMB transport's RFC 1002 session on TCP 139 crosses the cable. */
    struct netconn *t=netconn_new(NETCONN_TCP);assert(t && netconn_connect(t,&peer,139)==ERR_OK);
    uint8_t request[72]={0x81,0,0,68};ns_nb_name(request+4,"*SMBSERVER",0x20);ns_nb_name(request+38,"GUEST",0);
    assert(netconn_write(t,request,72,NETCONN_COPY)==ERR_OK);
    assert(netconn_recv(t,&in)==ERR_OK);uint8_t answer[4];assert(netbuf_copy(in,answer,4)==4 && answer[0]==0x82);netbuf_delete(in);
    netconn_close(t);netconn_delete(t);
    struct ciuki_dialup live=get();assert(live.received && live.transmitted);
    assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&live,&owner));r=wait_for(CIUKI_DUN_OFFLINE,20000);assert(!r.error && !owner.refs && !lease);
    printf("PASS dcc guest: CLIENT, 169.254.55.2, host named %s, %s session, disconnect\n",name,unc);
    return 0;
}
static void run_pair(const char *host_password,const char *guest_password,int expect)
{
    int pair[2];assert(!cable_pair(pair));
    int child=cable_fork();assert(child>=0);
    if(!child) {cable_close(pair[0]);cable=pair[1];int e=host(host_password,expect);cu_host_shutdown();cable_exit(e);}
    cable_close(pair[1]);cable=pair[0];
    int e=guest(guest_password,expect);assert(!e);
    assert(!cable_wait(child));
    cable_close(cable);
}
int main(int argc,char **argv)
{
    /* Each scenario runs in fresh processes: one lwIP stack per process. */
    if(argc==2 && !strcmp(argv[1],"good")) {run_pair("cable","cable",0);cu_host_shutdown();return 0;}
    if(argc==2 && !strcmp(argv[1],"refused")) {run_pair("cable","wrong",-EACCES);cu_host_shutdown();return 0;}
    fprintf(stderr,"usage: dcc-test good|refused\n");return 2;
}
