/* Dial-Up Server (fx-bc-nw5): two processes with the pinned lwIP stack and
 * the production serial Dial-Up slot (src/kernel/net/lwip/dialup.c) joined
 * by a socketpair. The server process answers with CIUKI_DUN_ANSWER; the
 * other process first plays the server's modem (OK to the initialisation,
 * RING, CONNECT after ATA), then dials in as a production Dial-Up client on
 * the connected line (CIUKI_DUN_DIRECT, the modem's data mode). Checks the
 * Hayes answer sequence, the PPP server with a share-level password and any
 * caller name, 169.254.55.1/.2, a TCP session to the server, monitoring
 * again after the caller hangs up, Disconnect User, a refused password that
 * keeps the server monitoring, and No caller access ending it normally.
 * fx-pppqual round 2: the server role's user field is its computer name
 * (1-15 characters 0x21-0x7e, refused otherwise), and the status shows
 * monitoring as soon as the caller's Terminate-Request arrives, before the
 * hang-up that follows LCP's Stopping timer.
 * Run through tests/host/lwip/dunserver_run.py with nice -n 19.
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
#include "lwip/api.h"
#include "../../../src/kernel/net/lwip/dialup.h"
#include <ciuki/boot_buffers.h>   /* lwip_buffers_reserve (fx-bootmap3) */
int cable_pair(int[2]);int cable_fork(void);void cable_exit(int);void cable_close(int);int cable_wait(int);int cable_pid(void);int cable_io(int,void *,unsigned,int);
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

/* ---- the COM port of this process: one end of the telephone line */
static int line=-1;static uint32_t lease;static unsigned leases,dtr_drops;
int com_lease_open(unsigned i,unsigned kind,uint32_t id,uint32_t *g,const char **reason)
{(void)id;(void)reason;assert(i==1 && kind==CIUKI_COM_OWNER_NATIVE);if(lease)return -EBUSY;*g=lease=++leases;return 0;}
void com_close(unsigned i,uint32_t g) {(void)i;assert(g==lease);lease=0;}
int com_control(unsigned i,uint32_t g,uint32_t op,void *v,unsigned size,bool write)
{
    (void)i;(void)size;(void)write;assert(g==lease);
    if(op==COM_SET_LINE)assert(((struct ciuki_com_line *)v)->data_bits==8);
    else if(op==COM_GET_STATUS) {struct ciuki_com_status *s=v;s->modem=0x80;s->errors=0;}
    else {assert(op==COM_SET_MODEM);if(!((struct ciuki_com_modem *)v)->outputs)dtr_drops++;}
    return 0;
}
int com_transfer(unsigned i,uint32_t g,void *bytes,unsigned n,bool write)
{
    (void)i;assert(g==lease);
    if(write && n>7)n=7;if(!write && n>5)n=5;    /* fragmented UART transfers */
    int r=cable_io(line,bytes,n,write);
    return r==-1 ? -EAGAIN : r<0 ? -EIO : r;
}
static sys_sem_t initialized;
static void ready(void *unused) {(void)unused;sys_sem_signal(&initialized);}
static void start_stack(void)
{assert(!lwip_buffers_reserve()); /* fx-bootmap3: kmain's lwIP pools/sync backing first */ assert(sys_sem_new(&initialized,0)==ERR_OK);assert(!cu_workspace_init());tcpip_init(ready,NULL);assert(sys_arch_sem_wait(&initialized,2000)!=SYS_ARCH_TIMEOUT);sys_sem_free(&initialized);assert(!net_dialup_init());}
static struct ciuki_dialup get(void) {struct ciuki_dialup r={.version=1,.size=sizeof(r)};assert(!net_dialup_control(CIUKI_DUN_GET,&r,&owner));assert(!r.password[0]);return r;}
static struct ciuki_dialup wait_for(unsigned want,int connected,unsigned ms)
{
    uint64_t end=cu_now()+ms;struct ciuki_dialup r;
    do {r=get();if(r.state==want && (connected<0 || (connected ? r.address!=0 : r.address==0)) && (want!=CIUKI_DUN_OFFLINE || !net_dialup_busy()))return r;cu_sleep(5);}while(cu_now()<end);
    fprintf(stderr,"%d: state %u wanted %u error %d\n",cable_pid(),r.state,want,r.error);assert(0);return r;
}
static void control(unsigned op,uint32_t flags,const char *user,const char *password,int expect)
{
    struct ciuki_dialup r=get();r.port=1;r.baud=57600;r.flags=flags;
    snprintf(r.user,sizeof(r.user),"%s",user);snprintf(r.password,sizeof(r.password),"%s",password);
    int e=net_dialup_control(op,&r,&owner);
    if(e!=expect) {fprintf(stderr,"%d: op %u flags %#x: %d, expected %d\n",cable_pid(),op,flags,e,expect);assert(0);}
    assert(!r.password[0]);
}

/* ---- the server's modem, played by the caller process */
static int expect_command(const char *command,unsigned ms)
{
    /* PPP bytes of a finished call may still be on the line: find "AT...\r". */
    char window[64]={0};unsigned at=0;uint64_t end=cu_now()+ms;
    while(cu_now()<end) {
        char c;int r=cable_io(line,&c,1,0);
        if(r==-1) {cu_sleep(2);continue;}
        if(r<0)return -1;
        if(c=='A' && !at) {window[at++]=c;continue;}
        if(!at)continue;
        if(c=='\r') {window[at]=0;if(!strcmp(window,command))return 0;fprintf(stderr,"modem got %s, wanted %s\n",window,command);return -1;}
        if(at<sizeof(window)-1)window[at++]=c;else at=0;
    }
    return -1;
}
static void modem_says(const char *text)
{
    for(unsigned at=0;text[at];) {int r=cable_io(line,(void *)(text+at),(unsigned)strlen(text+at),1);if(r>0)at+=(unsigned)r;else cu_sleep(1);}
}
static void answer_call(void)
{
    assert(!expect_command("ATE0V1",8000));modem_says("\r\nOK\r\n");
    assert(!expect_command("ATS0=0",3000));modem_says("\r\nOK\r\n");
    cu_sleep(150);modem_says("\r\nRING\r\n");
    assert(!expect_command("ATA",3000));modem_says("\r\nCONNECT 33600\r\n");
}

/* ---- server: Dial-Up Server with a listening TCP service */
static uint32_t caller_flags=CIUKI_DUN_DIRECT;static int bulk;
static char bulk_byte(unsigned i) {return (char)("the quick brown fox jumps over the lazy dog "[i%43]);}
static int server(const char *password,uint32_t flags,int scenario)
{
    start_stack();
    struct netconn *service=netconn_new(NETCONN_TCP);assert(service);
    assert(netconn_bind(service,IP4_ADDR_ANY,139)==ERR_OK && netconn_listen(service)==ERR_OK);
    /* Answering calls needs an administrator in syscalls.c; here the
     * provider is called directly. A cable role cannot be combined. */
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_ANSWER|CIUKI_DUN_CABLE_HOST,"",password,-EINVAL);
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_ANSWER|CIUKI_DUN_DEFAULT_ROUTE,"",password,-EINVAL);
    control(CIUKI_DUN_DISCONNECT,CIUKI_DUN_CALLER,"","",-EINVAL);
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_ANSWER|flags,"ABCDEFGHIJKLMNOP",password,-EINVAL);  /* 16 characters */
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_ANSWER|flags,"DUN HOST",password,-EINVAL);
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_CABLE_HOST,"\tHOST",password,-EINVAL);
    control(CIUKI_DUN_CONNECT,CIUKI_DUN_ANSWER|flags,scenario==1 ? "" : "DUNHOST",password,0);
    struct ciuki_dialup r=get();assert(r.state==CIUKI_DUN_DIALING && (r.flags&CIUKI_DUN_ANSWER));
    assert(!strcmp(r.user,scenario==1 ? "" : "DUNHOST"));
    if(scenario==1) {
        /* The caller's password is refused: the server keeps monitoring. */
        uint64_t end=cu_now()+30000;
        while(cu_now()<end && dtr_drops==0)cu_sleep(10);
        assert(dtr_drops==1 && leases==1); /* the same COM lease keeps monitoring */
        r=wait_for(CIUKI_DUN_DIALING,0,20000);assert(!r.error);
        control(CIUKI_DUN_DISCONNECT,0,"","",0);
        r=wait_for(CIUKI_DUN_OFFLINE,-1,20000);assert(!r.error && !lease && !owner.refs);
        netconn_delete(service);
        printf("PASS dial-up server: wrong caller password refused, line monitored again, No caller access\n");
        return 0;
    }
    for(unsigned call=0;call<2;call++) {
        r=wait_for(CIUKI_DUN_CONNECTED,1,30000);
        assert(r.address==PP_HTONL(0xa9fe3701u) && r.peer==PP_HTONL(0xa9fe3702u) && (r.flags&CIUKI_DUN_ANSWER));
        struct netconn *client;assert(netconn_accept(service,&client)==ERR_OK);
        struct netbuf *in;assert(netconn_recv(client,&in)==ERR_OK);
        char hello[16]={0};netbuf_copy(in,hello,sizeof(hello)-1);netbuf_delete(in);assert(!strcmp(hello,"woof"));
        assert(netconn_write(client,"ciuki",5,NETCONN_COPY)==ERR_OK);
        if(bulk) {   /* compressible text both ways through the MPPC history */
            char blob[3000];for(unsigned i=0;i<sizeof(blob);i++)blob[i]=bulk_byte(i);
            assert(netconn_write(client,blob,sizeof(blob),NETCONN_COPY)==ERR_OK);
            unsigned got=0;while(got<sizeof(blob)) {struct netbuf *m;assert(netconn_recv(client,&m)==ERR_OK);unsigned l=netbuf_len(m);assert(got+l<=sizeof(blob));netbuf_copy(m,blob+got,(u16_t)l);netbuf_delete(m);got+=l;}
            for(unsigned i=0;i<sizeof(blob);i++)assert(blob[i]==bulk_byte(i+7));
        }
        if(call==0) {
            /* The caller hangs up: monitoring again (DIALING, no address)
             * at the Terminate-Request, before the hang-up (DTR drop) at
             * the end of LCP's Stopping timer. */
            netconn_close(client);netconn_delete(client);
            r=wait_for(CIUKI_DUN_DIALING,0,20000);assert(!r.error && dtr_drops==0 && lease);
            uint64_t end=cu_now()+20000;while(cu_now()<end && dtr_drops==0)cu_sleep(5);
            r=wait_for(CIUKI_DUN_DIALING,0,20000);assert(!r.error && dtr_drops==1 && lease);
        } else {
            /* Disconnect User: this call ends, the server keeps answering. */
            cu_sleep(300);
            control(CIUKI_DUN_DISCONNECT,CIUKI_DUN_CALLER,"","",0);
            r=wait_for(CIUKI_DUN_DIALING,0,20000);assert(!r.error);
            uint64_t end=cu_now()+20000;while(cu_now()<end && dtr_drops<2)cu_sleep(5);
            r=wait_for(CIUKI_DUN_DIALING,0,20000);assert(!r.error && dtr_drops==2);
            netconn_close(client);netconn_delete(client);
        }
    }
    /* No caller access: the server stops normally. */
    control(CIUKI_DUN_DISCONNECT,0,"","",0);
    r=wait_for(CIUKI_DUN_OFFLINE,-1,20000);assert(!r.error && !lease && !owner.refs);
    netconn_delete(service);
    printf("PASS dial-up server: computer name, RING/ATA/CONNECT, PPP server 169.254.55.1/.2, any caller name, TCP session, caller hang-up (monitoring before the hang-up), Disconnect User, No caller access\n");
    return 0;
}
static int caller(const char *password,int scenario)
{
    start_stack();
    if(scenario==1) {
        answer_call();
        control(CIUKI_DUN_CONNECT,CIUKI_DUN_DIRECT,"remote",password,0);
        struct ciuki_dialup r=wait_for(CIUKI_DUN_FAILED,-1,30000);assert(r.error==-EACCES);
        /* The server initialises its modem again for the next call (it may
         * be told to stop first: then it never writes). */
        if(!expect_command("ATE0V1",4000)) { modem_says("\r\nOK\r\n");if(!expect_command("ATS0=0",3000))modem_says("\r\nOK\r\n"); }
        printf("PASS dial-up caller: refused password\n");
        return 0;
    }
    for(unsigned call=0;call<2;call++) {
        answer_call();
        control(CIUKI_DUN_CONNECT,caller_flags,call?"another":"remote",password,0);
        struct ciuki_dialup r=wait_for(CIUKI_DUN_CONNECTED,1,30000);
        assert(r.address==PP_HTONL(0xa9fe3702u) && r.peer==PP_HTONL(0xa9fe3701u));
        struct netconn *t=netconn_new(NETCONN_TCP);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,r.peer);
        assert(t && netconn_connect(t,&peer,139)==ERR_OK && netconn_write(t,"woof",4,NETCONN_COPY)==ERR_OK);
        struct netbuf *in;assert(netconn_recv(t,&in)==ERR_OK);
        char reply[8]={0};netbuf_copy(in,reply,5);netbuf_delete(in);assert(!strcmp(reply,"ciuki"));
        if(bulk) {
            char blob[3000];unsigned got=0;while(got<sizeof(blob)) {struct netbuf *m;assert(netconn_recv(t,&m)==ERR_OK);unsigned l=netbuf_len(m);assert(got+l<=sizeof(blob));netbuf_copy(m,blob+got,(u16_t)l);netbuf_delete(m);got+=l;}
            for(unsigned i=0;i<sizeof(blob);i++)assert(blob[i]==bulk_byte(i));
            for(unsigned i=0;i<sizeof(blob);i++)blob[i]=bulk_byte(i+7);
            assert(netconn_write(t,blob,sizeof(blob),NETCONN_COPY)==ERR_OK);
        }
        netconn_close(t);netconn_delete(t);
        if(call==0) {
            struct ciuki_dialup live=get();
            assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&live,&owner));
            r=wait_for(CIUKI_DUN_OFFLINE,-1,20000);assert(!r.error && !lease);
        } else {
            /* The server drops this caller (Disconnect User): the link ends
             * from the peer side, reported as a lost connection. */
            uint64_t end=cu_now()+30000;
            do {r=get();if((r.state==CIUKI_DUN_OFFLINE || r.state==CIUKI_DUN_FAILED) && !net_dialup_busy())break;cu_sleep(5);}while(cu_now()<end);
            assert((r.state==CIUKI_DUN_OFFLINE || r.state==CIUKI_DUN_FAILED) && !lease);
        }
    }
    /* The modem initialisation after the second call, unless the server
     * already stopped (No caller access races it). */
    if(!expect_command("ATE0V1",4000)) { modem_says("\r\nOK\r\n");if(!expect_command("ATS0=0",3000))modem_says("\r\nOK\r\n"); }
    printf("PASS dial-up caller: two calls answered, hang-up and server-side Disconnect User\n");
    return 0;
}
static void run_pair(const char *server_password,const char *caller_password,uint32_t flags,int scenario)
{
    int pair[2];assert(!cable_pair(pair));
    int child=cable_fork();assert(child>=0);
    if(!child) {cable_close(pair[0]);line=pair[1];int e=server(server_password,flags,scenario);cu_host_shutdown();cable_exit(e);}
    cable_close(pair[1]);line=pair[0];
    int e=caller(caller_password,scenario);assert(!e);
    assert(!cable_wait(child));
    cable_close(line);
}
int main(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"good")) {run_pair("letmein","letmein",0,0);cu_host_shutdown();return 0;}
    if(argc==2 && !strcmp(argv[1],"encrypted")) {run_pair("letmein","letmein",CIUKI_DUN_ENCRYPTED_PASSWORD,0);cu_host_shutdown();return 0;}
    if(argc==2 && !strcmp(argv[1],"refused")) {run_pair("letmein","wrong",0,1);cu_host_shutdown();return 0;}
    /* NW-11: "Enable software compression" on both ends (MPPC, RFC 2118), and the caller offering it to a server that does not. */
    if(argc==2 && !strcmp(argv[1],"compress")) {caller_flags=CIUKI_DUN_DIRECT|CIUKI_DUN_COMPRESS;bulk=1;run_pair("letmein","letmein",CIUKI_DUN_COMPRESS,0);cu_host_shutdown();return 0;}
    if(argc==2 && !strcmp(argv[1],"compress-declined")) {caller_flags=CIUKI_DUN_DIRECT|CIUKI_DUN_COMPRESS;bulk=1;run_pair("letmein","letmein",0,0);cu_host_shutdown();return 0;}
    fprintf(stderr,"usage: dunserver-test good|encrypted|refused|compress|compress-declined\n");return 2;
}
