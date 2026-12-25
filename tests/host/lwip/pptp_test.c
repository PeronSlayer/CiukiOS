/* Independent PPTP server stub for the production Microsoft VPN Adapter
 * client (src/kernel/net/lwip/pptp.c) on the pinned lwIP stack. The peer is
 * written from the specifications, not from lwIP: a minimal TCP responder
 * (RFC 793), the RFC 2637 control protocol and enhanced GRE, an RFC 1661
 * PPP peer with MS-CHAPv2 (RFC 2759), MPPE (RFC 3078/3079, stateless
 * 128-bit) and IPCP (RFC 1332/1877), and a one-record DNS responder.
 * Run through tests/host/lwip/pptp_run.py with nice -n 19.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/security.h>
#include "lwip/tcpip.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include "lwip/dns.h"
#include "lwip/api.h"
#include "lwip/udp.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "../../../src/kernel/net/lwip/dialup.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <openssl/evp.h>
#include <openssl/provider.h>
#include "mppc_ref.h"
#include <ciuki/boot_buffers.h>   /* lwip_buffers_reserve (fx-bootmap3) */
int entropy_get(void *p,size_t n) {return getrandom(p,n,0)!=(ssize_t)n ? -EAGAIN : 0;}
struct security_subject {struct ciuki_credential c;int refs;bool live;};
static struct security_subject owner={.c={.uid=10,.session_id=4},.live=true};
static struct security_subject other={.c={.uid=11,.session_id=5},.live=true};
int security_subject_get(struct security_subject *s) {if(!s->live)return -EACCES;__atomic_add_fetch(&s->refs,1,__ATOMIC_SEQ_CST);return 0;}
void security_subject_put(struct security_subject *s) {__atomic_sub_fetch(&s->refs,1,__ATOMIC_SEQ_CST);}
bool security_subject_live(const struct security_subject *s) {return s && __atomic_load_n(&s->live,__ATOMIC_SEQ_CST);}
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) {return s ? &s->c : NULL;}
void ciuki_stack_dhcp_dns(struct netif *n,unsigned i,uint32_t a) {(void)n;(void)i;(void)a;}
void ciuki_dns_servers_changed(void) {}
void ciuki_stack_dhcp_begin(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_commit(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_option(struct netif *n,unsigned t,unsigned o,unsigned l,const struct pbuf *p,unsigned a) {(void)n;(void)t;(void)o;(void)l;(void)p;(void)a;}
/* Serial COM is not used by this fixture; dialup.c is linked for dispatch. */
int com_lease_open(unsigned i,unsigned kind,uint32_t id,uint32_t *g,const char **reason) {(void)i;(void)kind;(void)id;(void)g;(void)reason;return -ENODEV;}
void com_close(unsigned i,uint32_t g) {(void)i;(void)g;}
int com_control(unsigned i,uint32_t g,uint32_t op,void *v,unsigned size,bool write) {(void)i;(void)g;(void)op;(void)v;(void)size;(void)write;return -ENODEV;}
int com_transfer(unsigned i,uint32_t g,void *b,unsigned n,bool write) {(void)i;(void)g;(void)b;(void)n;(void)write;return -ENODEV;}

static uint16_t be16(const uint8_t *p) {return (uint16_t)(p[0]<<8|p[1]);}
static uint32_t be32(const uint8_t *p) {return (uint32_t)be16(p)<<16|be16(p+2);}
static void w16(uint8_t *p,unsigned v) {p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void w32(uint8_t *p,uint32_t v) {w16(p,v>>16);w16(p+2,v);}
#define CLIENT 0xc0a8010au   /* 192.168.1.10 on the LAN */
#define GATEWAY 0xc0a80101u
#define SERVER 0xcb007105u   /* 203.0.113.5, beyond the LAN gateway */
#define LAN_DNS 0xc0000235u  /* 192.0.2.53 */
#define OUTSIDE 0xc6336407u  /* 198.51.100.7: Internet host */
#define REMOTE 0x0a140009u   /* 10.20.0.9 on the private network */
static struct netif lan;
static unsigned scenario;
enum { NORMAL,BAD_PASSWORD,BUSY,NO_ECHO,REFUSE,PEER_IS_SERVER,QUIRKS };
static bool mppe_on;

/* ---- statistics observed by the assertions */
static unsigned split_answers,stopccrp,sccrq,ocrq,ccrq,stopccrq,echo_requests,echo_replies,lcp_terms,chap_ok,dns_queries,lan_udp,ip_echo,bad_gre,gre_seq_errors,acks_seen,lcp_echo;
static uint16_t client_call;static uint32_t next_client_seq;
static uint8_t ocrq_window[2];

/* ---- IPv4 output toward the client (tcpip_thread) */
static uint16_t sum16(const uint8_t *p,unsigned n,uint32_t s)
{for(unsigned i=0;i+1<n;i+=2)s+=be16(p+i);if(n&1)s+=(uint32_t)p[n-1]<<8;while(s>>16)s=(s&0xffff)+(s>>16);return (uint16_t)s;}
static void inject(uint32_t from,unsigned proto,const uint8_t *data,unsigned n)
{
    uint8_t b[2048];assert(n+20<=sizeof(b));memset(b,0,20);
    b[0]=0x45;w16(b+2,n+20);b[8]=64;b[9]=(uint8_t)proto;w32(b+12,from);w32(b+16,CLIENT);
    w16(b+10,(uint16_t)~sum16(b,20,0));memcpy(b+20,data,n);
    struct pbuf *p=pbuf_alloc(PBUF_RAW,(u16_t)(n+20),PBUF_RAM);assert(p && pbuf_take(p,b,(u16_t)(n+20))==ERR_OK);
    assert(lan.input(p,&lan)==ERR_OK);
}
/* ---- RFC 793 responder for the single control connection */
struct stub_tcp {bool open,fin;uint16_t port;uint32_t snd,rcv;uint8_t in[4096];unsigned used;};
static struct stub_tcp tcp;
static void tcp_segment(unsigned flags,const uint8_t *data,unsigned n)
{
    uint8_t s[1500];memset(s,0,20);w16(s,1723);w16(s+2,tcp.port);w32(s+4,tcp.snd);w32(s+8,tcp.rcv);
    unsigned hl=20;if(flags&2) {s[20]=2;s[21]=4;w16(s+22,1460);hl=24;}
    s[12]=(uint8_t)(hl/4<<4);s[13]=(uint8_t)flags;w16(s+14,65535);if(n)memcpy(s+hl,data,n);
    uint8_t pseudo[12];w32(pseudo,SERVER);w32(pseudo+4,CLIENT);pseudo[8]=0;pseudo[9]=6;w16(pseudo+10,hl+n);
    w16(s+16,(uint16_t)~sum16(s,hl+n,sum16(pseudo,12,0)));
    inject(SERVER,6,s,hl+n);
    tcp.snd+=n+((flags&3) ? 1 : 0);
}
static void control_send(unsigned type,uint8_t *m,unsigned length)
{
    w16(m,length);w16(m+2,1);w32(m+4,0x1A2B3C4Du);w16(m+8,type);w16(m+10,0);
    assert(tcp.open);tcp_segment(0x18,m,length);
}
/* ---- enhanced GRE (RFC 2637 4.1) */
static uint32_t server_seq;static uint32_t last_client_seq;static bool client_seq_any,ack_owed;
static void gre_send(const uint8_t *ppp,unsigned n,bool duplicate)
{
    uint8_t g[2048];unsigned at=8;
    g[0]=0x30;g[1]=(uint8_t)(client_seq_any ? 0x81 : 0x01);w16(g+2,0x880b);w16(g+4,n);w16(g+6,client_call);
    w32(g+at,duplicate ? server_seq-1 : server_seq);at+=4;if(!duplicate)server_seq++;
    if(client_seq_any) {w32(g+at,last_client_seq);at+=4;ack_owed=false;}
    memcpy(g+at,ppp,n);inject(SERVER,47,g,at+n);
}
static uint8_t last_frame[2048];static unsigned last_frame_n;
static void ppp_send(unsigned proto,const uint8_t *p,unsigned n)
{uint8_t b[2048]={0xff,0x03,(uint8_t)(proto>>8),(uint8_t)proto};memcpy(b+4,p,n);gre_send(b,n+4,false);memcpy(last_frame,b,n+4);last_frame_n=n+4;}
static void reply(unsigned proto,uint8_t code,uint8_t id,const uint8_t *p,unsigned n)
{uint8_t b[1024]={code,id,(uint8_t)((n+4)>>8),(uint8_t)(n+4)};if(n)memcpy(b+4,p,n);ppp_send(proto,b,n+4);}

/* ---- MS-CHAPv2 (RFC 2759) and MPPE keys (RFC 3079 3.3/3.4) */
static void digest(const char *name,const void *data,unsigned n,uint8_t *out)
{EVP_MD *md=EVP_MD_fetch(NULL,name,NULL);assert(md && EVP_Digest(data,n,out,NULL,md,NULL));EVP_MD_free(md);}
static void des_key(const uint8_t *seven,uint8_t key[8])
{
    key[0]=seven[0]&0xfe;key[1]=(uint8_t)((seven[0]<<7)|(seven[1]>>1))&0xfe;key[2]=(uint8_t)((seven[1]<<6)|(seven[2]>>2))&0xfe;
    key[3]=(uint8_t)((seven[2]<<5)|(seven[3]>>3))&0xfe;key[4]=(uint8_t)((seven[3]<<4)|(seven[4]>>4))&0xfe;key[5]=(uint8_t)((seven[4]<<3)|(seven[5]>>5))&0xfe;
    key[6]=(uint8_t)((seven[5]<<2)|(seven[6]>>6))&0xfe;key[7]=(uint8_t)(seven[6]<<1)&0xfe;
}
static const uint8_t challenge[16]={0x5b,0x5d,0x7c,0x7d,0x7b,0x3f,0x2f,0x3e,0x3c,0x2c,0x60,0x21,0x32,0x26,0x26,0x28};
static uint8_t start_receive[16],start_send[16]; /* server view */
static void get_key(const uint8_t master[16],const char *magic,uint8_t out[16])
{
    uint8_t b[16+40+84+40];memcpy(b,master,16);memset(b+16,0,40);memcpy(b+56,magic,84);memset(b+140,0xf2,40);
    uint8_t d[20];digest("SHA1",b,sizeof(b),d);memcpy(out,d,16);
}
static void verify_chap(const uint8_t *p,unsigned n)
{
    assert(p[0]==2 && p[1]==31);uint8_t data[160],result[32];
    assert(n==9+49 && p[4]==49 && !memcmp(p+5+49,"user",4));
    const char *secret=scenario==BAD_PASSWORD ? "wrong!" : "secret";
    uint8_t unicode[12];for(unsigned i=0;i<6;i++) {unicode[2*i]=(uint8_t)secret[i];unicode[2*i+1]=0;}
    uint8_t hash[21]={0},hashhash[16],challenge_hash[20],expected[24];
    digest("MD4",unicode,sizeof(unicode),hash);digest("MD4",hash,16,hashhash);
    memcpy(data,p+5,16);memcpy(data+16,challenge,16);memcpy(data+32,"user",4);digest("SHA1",data,36,challenge_hash);
    EVP_CIPHER *cipher=EVP_CIPHER_fetch(NULL,"DES-ECB",NULL);assert(cipher);
    for(unsigned i=0;i<3;i++) {uint8_t key[8];des_key(hash+7*i,key);EVP_CIPHER_CTX *ctx=EVP_CIPHER_CTX_new();int done;assert(ctx && EVP_EncryptInit_ex2(ctx,cipher,key,NULL,NULL) && EVP_CIPHER_CTX_set_padding(ctx,0) && EVP_EncryptUpdate(ctx,expected+8*i,&done,challenge_hash,8) && done==8);EVP_CIPHER_CTX_free(ctx);}
    EVP_CIPHER_free(cipher);
    if(memcmp(p+29,expected,24)) {const char *f="E=691 R=0 C=00000000000000000000000000000000 V=3";reply(0xc223,4,31,(const uint8_t *)f,(unsigned)strlen(f));return;}
    static const char magic1[]="Magic server to client signing constant",magic2[]="Pad to make it do more than one iteration";
    memcpy(data,hashhash,16);memcpy(data+16,expected,24);memcpy(data+40,magic1,sizeof(magic1)-1);digest("SHA1",data,40+sizeof(magic1)-1,result);
    memcpy(data,result,20);memcpy(data+20,challenge_hash,8);memcpy(data+28,magic2,sizeof(magic2)-1);digest("SHA1",data,28+sizeof(magic2)-1,result);
    uint8_t success[42]={'S','='};const char *hex="0123456789ABCDEF";for(unsigned i=0;i<20;i++) {success[2+2*i]=(uint8_t)hex[result[i]>>4];success[3+2*i]=(uint8_t)hex[result[i]&15];}
    reply(0xc223,3,31,success,sizeof(success));chap_ok++;
    /* RFC 3079 3.4: master key, then the asymmetric start keys (server side). */
    static const char m1[]="This is the MPPE Master Key";
    static const char m2[]="On the client side, this is the send key; on the server side, it is the receive key.";
    static const char m3[]="On the client side, this is the receive key; on the server side, it is the send key.";
    memcpy(data,hashhash,16);memcpy(data+16,expected,24);memcpy(data+40,m1,27);uint8_t d[20];digest("SHA1",data,67,d);
    get_key(d,m2,start_receive);get_key(d,m3,start_send);
}
/* RFC 3078 7.3 key change: SHA1(start|pad1|session|pad2), then RC4 of that
 * value under itself; the initial key omits the RC4 step. Stateless mode
 * changes the key once per coherency count. */
struct mppe {uint8_t start[16],session[16];unsigned count;};
static void rc4(const uint8_t key[16],uint8_t *data,unsigned n)
{
    EVP_CIPHER *c=EVP_CIPHER_fetch(NULL,"RC4",NULL);assert(c);EVP_CIPHER_CTX *x=EVP_CIPHER_CTX_new();int done;
    assert(x && EVP_EncryptInit_ex2(x,c,key,NULL,NULL) && EVP_EncryptUpdate(x,data,&done,data,(int)n) && done==(int)n);
    EVP_CIPHER_CTX_free(x);EVP_CIPHER_free(c);
}
static void key_change(struct mppe *m,bool initial)
{
    uint8_t b[16+40+16+40],d[20];memcpy(b,m->start,16);memset(b+16,0,40);memcpy(b+56,m->session,16);memset(b+72,0xf2,40);
    digest("SHA1",b,sizeof(b),d);memcpy(m->session,d,16);if(!initial)rc4(d,m->session,16);
}
static struct mppe rx_state,tx_state;
static void mppe_init(struct mppe *m,const uint8_t start[16]) {memcpy(m->start,start,16);memcpy(m->session,start,16);key_change(m,true);m->count=4095;}
static unsigned mppe_decrypt(uint8_t *p,unsigned n)
{
    assert(n>4 && (p[0]&0x10));unsigned count=be16(p)&0xfff;
    while(rx_state.count!=count) {rx_state.count=(rx_state.count+1)%4096;key_change(&rx_state,false);}
    rc4(rx_state.session,p+2,n-2);return n;
}
/* fx-gap61 NW-11: MPPC with MPPE (RFC 3078 4: compress, then encrypt; stateless, so A is set on every
 * frame and the history restarts each time). The reference codec is independent of the port. */
static bool mppc_on;static struct mref mppc_re,mppc_rd;static unsigned mppc_compressed_in,mppc_expanded_in,mppc_in_total;
static void mppe_send(unsigned proto,const uint8_t *data,unsigned n)
{
    uint8_t b[2400];tx_state.count=(tx_state.count+1)%4096;key_change(&tx_state,false);
    if(mppc_on) {
        uint8_t plain[1200],out[1400];unsigned k=0;assert(n<1100);
        if(proto<0x100)plain[k++]=(uint8_t)proto;else {plain[k++]=(uint8_t)(proto>>8);plain[k++]=(uint8_t)proto;}
        memcpy(plain+k,data,n);k+=n;mref_flush(&mppc_re);int restart;unsigned elen=mref_encode(&mppc_re,plain,k,out,&restart);
        if(elen<k) {w16(b,0xb000|tx_state.count);memcpy(b+2,out,elen);rc4(tx_state.session,b+2,elen);ppp_send(0xfd,b,2+elen);}
        else {w16(b,0x9000|tx_state.count);memcpy(b+2,plain,k);rc4(tx_state.session,b+2,k);ppp_send(0xfd,b,2+k);}
        return;
    }
    w16(b,0x9000|tx_state.count);w16(b+2,proto);memcpy(b+4,data,n);rc4(tx_state.session,b+2,n+2);ppp_send(0xfd,b,n+4);
}
/* ---- PPP peer */
static unsigned lcp_sent,ipcp_sent,ccp_sent,challenge_sent;
static void peer_ip(const uint8_t *p,unsigned n)
{
    assert(n>=32 && p[0]==0x45 && p[9]==17 && be32(p+12)==0x0a080002u);
    assert(be32(p+16)==REMOTE && be16(p+22)==7 && !memcmp(p+28,"ping",4));
    unsigned rl=n>32 ? n : 32;uint8_t r[640];assert(rl<=sizeof(r));memcpy(r,p,rl);memcpy(r+12,p+16,4);memcpy(r+16,p+12,4);memcpy(r+20,p+22,2);memcpy(r+22,p+20,2);memcpy(r+28,"pong",4);
    w16(r+2,(uint16_t)rl);w16(r+24,(uint16_t)(rl-20));   /* a padded request gets an answer of the same size */
    r[10]=r[11]=r[26]=r[27]=0;w16(r+10,(uint16_t)~sum16(r,20,0));
    if(mppe_on)mppe_send(0x21,r,rl);else ppp_send(0x21,r,rl);
    ip_echo++;
}
static void peer(const uint8_t *frame,unsigned n)
{
    unsigned at=0;assert(n>=4);
    if(frame[0]==0xff) {assert(frame[1]==3);at=2;}
    unsigned proto=be16(frame+at);at+=2;const uint8_t *p=frame+at;n-=at;
    if(proto==0xc021 && n>=4) {
        if(p[0]==1) {
            for(unsigned i=4;i+2<=n;i+=p[i+1]) {
                assert(p[i+1]>=2);
                assert(p[i]!=2 && p[i]!=7 && p[i]!=8); /* no ACCM, PFC or ACFC in a tunnel */
                if(p[i]==1)assert(be16(p+i+2)==1400);
            }
            reply(proto,2,p[1],p+4,n-4);
            if(!lcp_sent) {const uint8_t options[]={3,5,0xc2,0x23,0x81};reply(proto,1,77,options,sizeof(options));lcp_sent=1;}
        } else if(p[0]==2 && p[1]==77 && !challenge_sent) {uint8_t c[23]={16};memcpy(c+1,challenge,16);memcpy(c+17,"SERVER",6);reply(0xc223,1,31,c,23);challenge_sent=1;}
        else if(p[0]==5) {if(getenv("PPTP_DEBUG"))fprintf(stderr,"term id %u at %llu\n",p[1],(unsigned long long)cu_now());lcp_terms++;reply(proto,6,p[1],NULL,0);}
        else if(p[0]==10 && p[1]==200)split_answers++;
        else if(p[0]==9) {lcp_echo++;uint8_t e[64];memcpy(e,p+4,n-4);memset(e,0,4);reply(proto,10,p[1],e,n-4);}
    } else if(proto==0xc223 && n>=4)verify_chap(p,n);
    else if(proto==0x8021 && n>=4 && p[0]==1) {
        uint8_t desired[64];unsigned used=0;bool needs=false;
        for(unsigned i=4;i+2<=n;i+=p[i+1]) {
            if(p[i]==3 || p[i]==129 || p[i]==131) {
                desired[used++]=p[i];desired[used++]=6;
                const uint8_t local[]={10,8,0,2},dns1[]={10,8,0,53},dns2[]={10,8,0,54};
                const uint8_t *v=p[i]==3 ? local : p[i]==129 ? dns1 : dns2;
                memcpy(desired+used,v,4);used+=4;if(memcmp(p+i+2,v,4))needs=true;
            }
        }
        if(needs)reply(proto,3,p[1],desired,used);else reply(proto,2,p[1],p+4,n-4);
        /* PEER_IS_SERVER: the tunnel peer has the server's own address. */
        if(!ipcp_sent) {const uint8_t inner[]={3,6,10,8,0,1},outer[]={3,6,203,0,113,5};reply(proto,1,78,scenario==PEER_IS_SERVER ? outer : inner,6);ipcp_sent=1;}
    } else if(proto==0x80fd && n>=4 && p[0]==1) {
        if(mppe_on) {
            /* H (stateless) + S and L (128 and 40-bit offered), and the C bit exactly when software compression was asked for. */
            assert(n==10 && p[4]==18 && p[5]==6 && (p[9]&64) && (p[6]&1) && (mppc_on ? p[9]==0x61 : p[9]==0x60));reply(proto,2,p[1],p+4,n-4);
            if(!ccp_sent) {const uint8_t options[]={18,6,1,0,0,(uint8_t)(mppc_on ? 0x41 : 0x40)};reply(proto,1,79,options,sizeof(options));ccp_sent=1;
                mppe_init(&rx_state,start_receive);mppe_init(&tx_state,start_send);}
        } else reply(proto,n==4 ? 2 : 4,p[1],p+4,n-4);
    } else if(proto==0xfd && n>4) {
        uint8_t b[2400];memcpy(b,p,n);mppe_decrypt(b,n);
        if(mppc_on) {
            const uint8_t *d=b+2;unsigned dn=n-2;mppc_in_total++;
            assert((b[0]&0x80) && (b[0]&0x10));       /* stateless: flushed on every frame, encrypted */
            if(b[0]&0x20) {mref_flush(&mppc_rd);uint8_t *o;int r=mref_decode(&mppc_rd,b+2,n-2,&o);assert(r>0);d=o;dn=(unsigned)r;mppc_compressed_in++;}
            else mppc_expanded_in++;
            unsigned used=(d[0]&1)?1:2;assert(dn>used);
            if((used==1?d[0]:be16(d))==0x21)peer_ip(d+used,dn-used);
        } else {unsigned inner=be16(b+2);
        if(inner==0x21)peer_ip(b+4,n-4);}
    } else if(proto==0x21)peer_ip(p,n);
}
static void gre_input(const uint8_t *g,unsigned n)
{
    if(n<8 || (g[0]&0xef)!=0x20 || (g[1]&0x7f)!=1 || be16(g+2)!=0x880b || be16(g+6)!=0x4242) {bad_gre++;return;}
    unsigned at=8,length=be16(g+4);
    if(g[0]&0x10) {
        uint32_t seq=be32(g+at);at+=4;
        if(seq!=next_client_seq)gre_seq_errors++;next_client_seq=seq+1;
        last_client_seq=seq;client_seq_any=true;ack_owed=true;
    } else assert(!length);
    if(g[1]&0x80) {uint32_t ack=be32(g+at);at+=4;assert(ack<server_seq);acks_seen++;}
    assert(at+length==n);
    if(length)peer(g+at,length);
}
/* ---- control protocol (RFC 2637 section 2) */
static void control_message(const uint8_t *m,unsigned length)
{
    assert(be16(m+2)==1 && be32(m+4)==0x1A2B3C4Du && be16(m)==length);
    unsigned type=be16(m+8);uint8_t r[168];memset(r,0,sizeof(r));
    if(type==1) {
        assert(length==156 && be16(m+12)==0x0100);sccrq++;
        w16(r+12,0x0100);r[14]=scenario==REFUSE ? 4 : 1;w32(r+16,3);w32(r+20,3);memcpy(r+28,"stub",4);control_send(2,r,156);
    } else if(type==7) {
        assert(length==168);ocrq++;client_call=be16(m+12);memcpy(ocrq_window,m+32,2);
        w16(r+12,0x4242);w16(r+14,client_call);r[16]=scenario==BUSY ? 4 : 1;w32(r+20,64000);w16(r+24,16);w16(r+26,1);
        control_send(8,r,32);
        if(scenario!=BUSY) {w16(r+12,client_call);w32(r+16,0xffffffffu);w32(r+20,0xffffffffu);control_send(15,r,24);}
    } else if(type==12) {
        assert(length==16 && be16(m+12)==client_call);ccrq++;
        w16(r+12,0x4242);r[14]=3;control_send(13,r,148);
    } else if(type==3) {
        assert(length==16 && m[12]==1);stopccrq++;r[12]=1;control_send(4,r,16);
    } else if(type==5) {
        assert(length==16);echo_requests++;
        if(scenario!=NO_ECHO) {memcpy(r+12,m+12,4);r[16]=1;control_send(6,r,20);}
    } else if(type==4) {assert(length==16 && m[12]==1);stopccrp++;
    } else if(type==6) {assert(length==20 && be32(m+12)==0x77777777u && m[16]==1);echo_replies++;}
    else {fprintf(stderr,"unexpected control type %u length %u\n",type,length);assert(!"unexpected control message");}
}
static void tcp_input(const uint8_t *s,unsigned n)
{
    assert(be16(s+2)==1723);unsigned hl=(s[12]>>4)*4,flags=s[13];uint32_t seq=be32(s+4);
    if(flags&4) {tcp.open=false;return;}
    if(flags&2) {tcp=(struct stub_tcp){.open=true,.port=be16(s),.snd=1000,.rcv=seq+1};tcp_segment(0x12,NULL,0);return;}
    unsigned data=n-hl;
    if(data && seq==tcp.rcv) {
        assert(tcp.used+data<=sizeof(tcp.in));memcpy(tcp.in+tcp.used,s+hl,data);tcp.used+=data;tcp.rcv+=data;
        tcp_segment(0x10,NULL,0);
        while(tcp.used>=2 && tcp.used>=be16(tcp.in)) {unsigned length=be16(tcp.in);uint8_t m[256];assert(length<=sizeof(m));memcpy(m,tcp.in,length);memmove(tcp.in,tcp.in+length,tcp.used-length);tcp.used-=length;control_message(m,length);}
    } else if(data)tcp_segment(0x10,NULL,0);
    if((flags&1) && seq+data==tcp.rcv && !tcp.fin) {tcp.fin=true;tcp.rcv++;tcp_segment(0x11,NULL,0);tcp.open=false;}
}
static void dns_input(const uint8_t *u,unsigned n)
{
    const uint8_t *q=u+8;unsigned qn=n-8;assert(qn>12 && be16(q+4)==1);dns_queries++;
    uint8_t r[512];memcpy(r,q,qn);w16(r+2,0x8180);w16(r+6,1);unsigned at=qn;
    w16(r+at,0xc00c);w16(r+at+2,1);w16(r+at+4,1);w32(r+at+6,60);w16(r+at+10,4);w32(r+at+12,SERVER);at+=16;
    uint8_t d[600];w16(d,53);memcpy(d+2,u,2);w16(d+4,at+8);w16(d+6,0);memcpy(d+8,r,at);inject(LAN_DNS,17,d,at+8);
}
static unsigned link_down_sends;
static err_t lan_output(struct netif *n,struct pbuf *p,const ip4_addr_t *next)
{
    (void)next;
    if(!netif_is_link_up(n)) {   /* cable pulled: count GRE still pushed at it */
        uint8_t proto=0;if(pbuf_copy_partial(p,&proto,1,9)==1 && proto==47)link_down_sends++;return ERR_OK;
    }uint8_t b[2048];unsigned len=p->tot_len;assert(len<=sizeof(b) && pbuf_copy_partial(p,b,(u16_t)len,0)==len);
    unsigned hl=(b[0]&15)*4;uint32_t to=be32(b+16);
    assert(be32(b+12)==CLIENT);
    if(b[9]==6 && to==SERVER)tcp_input(b+hl,len-hl);
    else if(b[9]==47 && to==SERVER)gre_input(b+hl,len-hl);
    else if(b[9]==17 && to==LAN_DNS && be16(b+hl+2)==53)dns_input(b+hl,len-hl);
    else if(b[9]==17)lan_udp++;
    return ERR_OK;
}
static err_t lan_init(struct netif *n) {n->output=lan_output;n->mtu=1500;n->flags=NETIF_FLAG_BROADCAST|NETIF_FLAG_LINK_UP;n->name[0]='l';n->name[1]='n';return ERR_OK;}
static uint32_t saved_dns;
static void setup(void *unused)
{
    (void)unused;ip4_addr_t a,m,g;ip4_addr_set_u32(&a,PP_HTONL(CLIENT));ip4_addr_set_u32(&m,PP_HTONL(0xffffff00u));ip4_addr_set_u32(&g,PP_HTONL(GATEWAY));
    assert(netif_add(&lan,&a,&m,&g,NULL,lan_init,tcpip_input));netif_set_default(&lan);netif_set_up(&lan);
    ip_addr_t d;ip_addr_set_ip4_u32(&d,PP_HTONL(LAN_DNS));dns_setserver(0,&d);saved_dns=PP_HTONL(LAN_DNS);
}
/* ---- assertions run on tcpip_thread */
struct probe {struct netif *server,*remote,*outside,*fallback;uint32_t dns;};
static void probe_core(void *v)
{
    struct probe *r=v;ip4_addr_t a;
    ip4_addr_set_u32(&a,PP_HTONL(SERVER));r->server=ip4_route(&a);
    ip4_addr_set_u32(&a,PP_HTONL(REMOTE));r->remote=ip4_route(&a);
    ip4_addr_set_u32(&a,PP_HTONL(OUTSIDE));r->outside=ip4_route(&a);
    r->fallback=netif_default;r->dns=ip4_addr_get_u32(ip_2_ip4(dns_getserver(0)));
}
static struct probe probe(void) {struct probe r;assert(tcpip_callback_wait(probe_core,&r)==ERR_OK);return r;}
static void server_cdn(void *unused) {(void)unused;uint8_t r[148]={0};w16(r+12,0x4242);r[14]=3;control_send(13,r,148);}
static void server_stop(void *unused) {(void)unused;uint8_t r[16]={0};r[12]=1;control_send(3,r,16);}
static void server_echo(void *unused) {(void)unused;uint8_t r[16]={0};w32(r+12,0x77777777u);control_send(5,r,16);}
static void server_quirks(void *unused)
{
    (void)unused;uint8_t r[168]={0};
    w16(r+12,0x7777);control_send(15,r,24);          /* SLI, foreign Call ID */
    control_send(14,r,40);                            /* WEN */
    control_send(99,r,16);                            /* unknown type */
    w16(r+12,0x0100);r[14]=1;control_send(2,r,156);   /* SCCRP out of phase */
}
/* A data packet whose GRE header is split across two pbufs. */
static void server_split(void *unused)
{
    (void)unused;uint8_t r[32],g[64];
    /* An LCP Echo-Request (id 200): the client answers it through the tunnel. */
    uint8_t lcp[]={0xff,0x03,0xc0,0x21,9,200,0,8,0,0,0,0};unsigned n=sizeof(lcp);
    g[0]=0x30;g[1]=0x81;w16(g+2,0x880b);w16(g+4,n);w16(g+6,client_call);w32(g+8,server_seq++);w32(g+12,last_client_seq);memcpy(g+16,lcp,n);
    (void)r;uint8_t b[128];memset(b,0,20);b[0]=0x45;w16(b+2,20+16+n);b[8]=64;b[9]=47;w32(b+12,SERVER);w32(b+16,CLIENT);w16(b+10,(uint16_t)~sum16(b,20,0));memcpy(b+20,g,16+n);
    struct pbuf *head=pbuf_alloc(PBUF_RAW,26,PBUF_RAM),*rest=pbuf_alloc(PBUF_RAW,(u16_t)(20+16+n-26),PBUF_RAM);
    assert(head && rest && pbuf_take(head,b,26)==ERR_OK && pbuf_take(rest,b+26,(u16_t)(20+16+n-26))==ERR_OK);
    pbuf_cat(head,rest);assert(lan.input(head,&lan)==ERR_OK);
}
static void lan_link(void *up) {if(up)netif_set_link_up(&lan);else netif_set_link_down(&lan);}
static void server_duplicate(void *unused) {(void)unused;assert(last_frame_n);gre_send(last_frame,last_frame_n,true);}
static void server_ack(void *unused) {(void)unused;if(ack_owed) {uint8_t g[12]={0x20,0x81,0x88,0x0b,0,0};w16(g+6,client_call);w32(g+8,last_client_seq);inject(SERVER,47,g,12);ack_owed=false;}}
static void reset_peer(void *unused)
{
    (void)unused;memset(&tcp,0,sizeof(tcp));server_seq=0;client_seq_any=ack_owed=false;next_client_seq=0;last_frame_n=0;
    lcp_sent=ipcp_sent=ccp_sent=challenge_sent=0;
}

static struct ciuki_dialup get(struct security_subject *s)
{struct ciuki_dialup r={.version=1,.size=sizeof(r),.flags=CIUKI_DUN_VPN};int e=net_dialup_control(CIUKI_DUN_GET,&r,s);assert(!e);assert(!r.password[0] && (r.flags&CIUKI_DUN_VPN));return r;}
static struct ciuki_dialup wait_state(unsigned want,unsigned ms)
{
    uint64_t end=cu_now()+ms;struct ciuki_dialup r;
    do {r=get(&owner);if(r.state==want && (want!=CIUKI_DUN_FAILED && want!=CIUKI_DUN_OFFLINE ? 1 : !net_dialup_busy()))return r;
        if(r.state==CIUKI_DUN_FAILED && want!=CIUKI_DUN_FAILED && !net_dialup_busy())break;cu_sleep(5);}while(cu_now()<end);
    fprintf(stderr,"state %u wanted %u error %d sccrq %u ocrq %u chap %u ccrq %u stop %u\n",r.state,want,r.error,sccrq,ocrq,chap_ok,ccrq,stopccrq);assert(0);return r;
}
static int connect_vpn(const char *server,uint32_t flags)
{
    if(!net_dialup_busy())assert(tcpip_callback_wait(reset_peer,NULL)==ERR_OK);
    struct ciuki_dialup r=get(&owner);r.flags=CIUKI_DUN_VPN|flags;r.port=3;r.baud=9600;
    snprintf(r.phone,sizeof(r.phone),"%s",server);strcpy(r.user,"user");strcpy(r.password,"secret");
    int e=net_dialup_control(CIUKI_DUN_CONNECT,&r,&owner);assert(!r.password[0]);return e;
}
static void disconnect(void)
{struct ciuki_dialup r=get(&owner);assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));}
static void payload(void)
{
    struct netconn *c=netconn_new(NETCONN_UDP);assert(c);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,PP_HTONL(REMOTE));assert(netconn_connect(c,&peer,7)==ERR_OK);
    struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,"ping",4)==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);
    netconn_set_nonblocking(c,1);uint64_t end=cu_now()+3000;err_t e;do {e=netconn_recv(c,&b);if(e==ERR_OK)break;assert(e==ERR_WOULDBLOCK);cu_sleep(5);}while(cu_now()<end);
    char out[4];assert(e==ERR_OK && netbuf_len(b)==4 && netbuf_copy(b,out,4)==4 && !memcmp(out,"pong",4));netbuf_delete(b);assert(netconn_delete(c)==ERR_OK);
}
/* A compressible request: "ping" and 500 zero bytes (the stateless history is empty for every frame). */
static void payload_big(void)
{
    struct netconn *c=netconn_new(NETCONN_UDP);assert(c);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,PP_HTONL(REMOTE));assert(netconn_connect(c,&peer,7)==ERR_OK);
    static const char body[504]="ping";
    struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,body,sizeof(body))==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);
    netconn_set_nonblocking(c,1);uint64_t end=cu_now()+3000;err_t e;do {e=netconn_recv(c,&b);if(e==ERR_OK)break;assert(e==ERR_WOULDBLOCK);cu_sleep(5);}while(cu_now()<end);
    char out[4];assert(e==ERR_OK && netbuf_len(b)==sizeof(body) && netbuf_copy(b,out,4)==4 && !memcmp(out,"pong",4));netbuf_delete(b);assert(netconn_delete(c)==ERR_OK);
}
static void outside_datagram(void)
{
    struct netconn *c=netconn_new(NETCONN_UDP);assert(c);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,PP_HTONL(OUTSIDE));assert(netconn_connect(c,&peer,9)==ERR_OK);
    struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,"lan!",4)==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);assert(netconn_delete(c)==ERR_OK);
}
static sys_sem_t initialized;
static void ready(void *unused) {(void)unused;sys_sem_signal(&initialized);}
static void offline_checks(void)
{
    struct probe p=probe();
    assert(p.fallback==&lan && p.server==&lan && p.remote==&lan && p.dns==saved_dns);
    assert(!owner.refs && !net_dialup_busy());
}
int main(void)
{
    OSSL_PROVIDER *normal=OSSL_PROVIDER_load(NULL,"default"),*legacy=OSSL_PROVIDER_load(NULL,"legacy");assert(normal && legacy);
    assert(!lwip_buffers_reserve());   /* fx-bootmap3: kmain's lwIP pools/sync backing first */
    assert(sys_sem_new(&initialized,0)==ERR_OK);assert(!cu_workspace_init());tcpip_init(ready,NULL);assert(sys_arch_sem_wait(&initialized,2000)!=SYS_ARCH_TIMEOUT);sys_sem_free(&initialized);
    assert(tcpip_callback_wait(setup,NULL)==ERR_OK);assert(!net_dialup_init());

    /* Validation: the tunnel slot accepts a host name or address only. */
    assert(connect_vpn("",0)==-EINVAL && connect_vpn("bad host",0)==-EINVAL && connect_vpn("-x",0)==-EINVAL);
    assert(connect_vpn("203.0.113.5",CIUKI_DUN_DIRECT)==-EINVAL && connect_vpn("203.0.113.5",CIUKI_DUN_CABLE_GUEST)==-EINVAL);

    /* 1. Windows 98 default: encrypted data, default gateway on the remote
     * network, server-assigned DNS; host route keeps GRE/TCP on the LAN. */
    scenario=NORMAL;mppe_on=true;
    assert(!connect_vpn("203.0.113.5",CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_ENCRYPT_DATA|CIUKI_DUN_DEFAULT_ROUTE));
    assert(connect_vpn("203.0.113.5",CIUKI_DUN_ENCRYPT_DATA)==-EBUSY);
    struct ciuki_dialup r=wait_state(CIUKI_DUN_CONNECTED,8000);
    assert(r.address==PP_HTONL(0x0a080002u) && r.peer==PP_HTONL(0x0a080001u) && r.dns[0]==PP_HTONL(0x0a080035u) && r.dns[1]==PP_HTONL(0x0a080036u));
    assert(sccrq==1 && ocrq==1 && be16(ocrq_window)==64 && chap_ok==1 && ccp_sent);
    struct probe p=probe();
    assert(p.server==&lan && p.fallback!=&lan && p.remote==p.fallback && p.outside==p.fallback && p.dns==PP_HTONL(0x0a080035u));
    payload();payload();assert(ip_echo==2 && !bad_gre && !gre_seq_errors && acks_seen);
    /* A duplicated GRE sequence number is discarded (RFC 2637 4.3). */
    uint32_t received=get(&owner).received;assert(tcpip_callback_wait(server_duplicate,NULL)==ERR_OK);cu_sleep(50);assert(get(&owner).received==received);
    assert(tcpip_callback_wait(server_ack,NULL)==ERR_OK);
    /* Server keep-alive and SLI are answered/accepted without a failure. */
    assert(tcpip_callback_wait(server_echo,NULL)==ERR_OK);uint64_t end=cu_now()+2000;while(!echo_replies && cu_now()<end)cu_sleep(5);assert(echo_replies==1);
    assert(get(&owner).state==CIUKI_DUN_CONNECTED);
    /* Session ownership and generations follow the serial slot. */
    struct ciuki_dialup foreign={.version=1,.size=sizeof(foreign),.flags=CIUKI_DUN_VPN};assert(net_dialup_control(CIUKI_DUN_GET,&foreign,&other)==-EACCES);
    struct ciuki_dialup stale=get(&owner);stale.generation--;assert(net_dialup_control(CIUKI_DUN_DISCONNECT,&stale,&owner)==-EAGAIN);
    assert(net_dialup_busy()==-EBUSY);
    /* Client keep-alive after 60 s of control silence. */
    cu_host_clock_offset(61000);end=cu_now()+2000;while(!echo_requests && cu_now()<end)cu_sleep(5);assert(echo_requests==1);
    end=cu_now()+2000;while(!__atomic_load_n(&lcp_echo,__ATOMIC_SEQ_CST) && cu_now()<end)cu_sleep(5);
    assert(get(&owner).state==CIUKI_DUN_CONNECTED && lcp_echo);
    disconnect();r=wait_state(CIUKI_DUN_OFFLINE,8000);
    /* Upstream lwIP repeats Terminate-Request once when MPPE goes down
     * with LCP (ccp.c ccp_down); the peer acknowledges both. */
    assert(!r.error && lcp_terms>=1 && ccrq==1 && stopccrq==1 && !r.address);
    offline_checks();
    struct ciuki_dialup hidden={.version=1,.size=sizeof(hidden),.flags=CIUKI_DUN_VPN};assert(!net_dialup_control(CIUKI_DUN_GET,&hidden,&other) && !hidden.phone[0] && !hidden.received);

    /* 2. Default gateway cleared: class-based route to the private network,
     * Internet traffic stays on the LAN; host name resolved through DNS. */
    mppe_on=false;
    assert(!connect_vpn("vpn.example.test",0));r=wait_state(CIUKI_DUN_CONNECTED,8000);assert(dns_queries==1);
    p=probe();assert(p.fallback==&lan && p.server==&lan && p.remote!=&lan && p.outside==&lan && p.dns==PP_HTONL(0x0a080035u));
    payload();unsigned before=lan_udp;outside_datagram();end=cu_now()+1000;while(lan_udp==before && cu_now()<end)cu_sleep(5);assert(lan_udp==before+1);
    /* The server clears the call: the client reports the drop and stops. */
    assert(tcpip_callback_wait(server_cdn,NULL)==ERR_OK);r=wait_state(CIUKI_DUN_FAILED,8000);assert(r.error==-ECONNRESET && stopccrq==2);
    offline_checks();

    /* 3. Wrong password: MS-CHAPv2 failure, call and control cleared. */
    scenario=BAD_PASSWORD;unsigned cleared=ccrq;
    assert(!connect_vpn("203.0.113.5",CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_DEFAULT_ROUTE));r=wait_state(CIUKI_DUN_FAILED,12000);
    assert(r.error==-EACCES && ccrq==cleared+1);offline_checks();

    /* 4. OCRP busy and SCCRP not authorized. */
    scenario=BUSY;assert(!connect_vpn("203.0.113.5",0));r=wait_state(CIUKI_DUN_FAILED,8000);assert(r.error==-EBUSY);offline_checks();
    scenario=REFUSE;assert(!connect_vpn("203.0.113.5",0));r=wait_state(CIUKI_DUN_FAILED,8000);assert(r.error==-EACCES);offline_checks();

    /* 5. Server StopCCRQ while connected, then an unanswered keep-alive. */
    scenario=NORMAL;assert(!connect_vpn("203.0.113.5",CIUKI_DUN_DEFAULT_ROUTE));wait_state(CIUKI_DUN_CONNECTED,8000);
    assert(tcpip_callback_wait(server_stop,NULL)==ERR_OK);r=wait_state(CIUKI_DUN_FAILED,8000);assert(r.error==-ECONNRESET && stopccrp==1);offline_checks();
    scenario=NO_ECHO;assert(!connect_vpn("203.0.113.5",CIUKI_DUN_DEFAULT_ROUTE));wait_state(CIUKI_DUN_CONNECTED,8000);
    unsigned echoes=echo_requests;cu_host_clock_offset(130000);end=cu_now()+2000;while(echo_requests==echoes && cu_now()<end)cu_sleep(5);assert(echo_requests==echoes+1);
    cu_host_clock_offset(200000);r=wait_state(CIUKI_DUN_FAILED,10000);assert(r.error==-ETIMEDOUT);offline_checks();

    /* 6. Logoff of the owning session ends the tunnel without an error. */
    scenario=NORMAL;assert(!connect_vpn("203.0.113.5",CIUKI_DUN_DEFAULT_ROUTE));wait_state(CIUKI_DUN_CONNECTED,8000);
    owner.live=false;end=cu_now()+10000;while(net_dialup_busy() && cu_now()<end)cu_sleep(5);owner.live=true;
    assert(!net_dialup_busy() && !owner.refs);offline_checks();
    /* 7. review HIGH 1b: the tunnel peer is the server's own address, so the
     * interface loop routes the server into the tunnel; GRE and the control
     * connection stay on the LAN, data and keep-alives still flow. */
    /* PPTP_ONLY_LOWER=1 skips to scenario 8 (failing-before evidence). */
    if(!getenv("PPTP_ONLY_LOWER")) {
    scenario=PEER_IS_SERVER;unsigned replies=echo_replies,cleared7=ccrq;
    assert(!connect_vpn("203.0.113.5",CIUKI_DUN_DEFAULT_ROUTE));r=wait_state(CIUKI_DUN_CONNECTED,8000);assert(r.peer==PP_HTONL(SERVER));
    payload();assert(tcpip_callback_wait(server_echo,NULL)==ERR_OK);end=cu_now()+2000;while(echo_replies==replies && cu_now()<end)cu_sleep(5);assert(echo_replies==replies+1);
    /* review LOW 4 and 6: tolerated control messages and a split GRE header. */
    assert(tcpip_callback_wait(server_quirks,NULL)==ERR_OK);assert(tcpip_callback_wait(server_split,NULL)==ERR_OK);
    end=cu_now()+2000;while(!split_answers && cu_now()<end)cu_sleep(5);assert(split_answers==1 && get(&owner).state==CIUKI_DUN_CONNECTED);
    payload();disconnect();r=wait_state(CIUKI_DUN_OFFLINE,8000);assert(!r.error && ccrq==cleared7+1);offline_checks();
    }

    /* 8. review HIGH 1a: the interface that reached the server goes down
     * under a default-route tunnel: the tunnel closes at once with
     * -ENETDOWN instead of routing GRE into itself. */
    scenario=NORMAL;assert(!connect_vpn("203.0.113.5",CIUKI_DUN_DEFAULT_ROUTE));wait_state(CIUKI_DUN_CONNECTED,8000);
    uint64_t dropped_at=cu_now();assert(tcpip_callback_wait(lan_link,NULL)==ERR_OK);
    r=wait_state(CIUKI_DUN_FAILED,3000);assert(r.error==-ENETDOWN && cu_now()-dropped_at<3000 && !link_down_sends);
    struct probe down=probe();assert(down.fallback==&lan);
    assert(tcpip_callback_wait(lan_link,(void *)1)==ERR_OK);offline_checks();
    /* 9. NW-11: MPPE-128 with MPPC software compression (CCP option 18 with H, S and C). */
    scenario=NORMAL;mppe_on=true;mppc_on=true;mref_flush(&mppc_re);mref_flush(&mppc_rd);
    assert(!connect_vpn("203.0.113.5",CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_ENCRYPT_DATA|CIUKI_DUN_DEFAULT_ROUTE|CIUKI_DUN_COMPRESS));
    r=wait_state(CIUKI_DUN_CONNECTED,8000);assert(ccp_sent);
    {unsigned before_echo=ip_echo;for(unsigned i=0;i<6;i++){payload();payload_big();}
     if(getenv("PPTP_DEBUG"))fprintf(stderr,"mppc total=%u compressed=%u expanded=%u echo=%u before=%u bad_gre=%u\n",mppc_in_total,mppc_compressed_in,mppc_expanded_in,ip_echo,before_echo,bad_gre);
     assert(ip_echo==before_echo+12 && mppc_in_total>=12 && mppc_compressed_in+mppc_expanded_in==mppc_in_total && mppc_compressed_in>=1 && !bad_gre);}
    if(getenv("PPTP_DEBUG"))fprintf(stderr,"mppc total=%u compressed=%u expanded=%u echo=%u\n",mppc_in_total,mppc_compressed_in,mppc_expanded_in,ip_echo);
    disconnect();r=wait_state(CIUKI_DUN_OFFLINE,8000);offline_checks();mppc_on=false;mppe_on=false;
    puts("PASS actual lwIP PPTP: SCCRQ/OCRQ/SLI/Echo/CCRQ-CDN/StopCCRQ, enhanced GRE seq/ack/duplicate drop, MS-CHAPv2 + stateless MPPE-128 and MPPE+MPPC (RFC 2118 reference peer) both directions, IPCP/DNS, default gateway, host route to the server, class route, DNS host name, server clear/stop, bad password, busy/refused, keep-alive timeout, ownership and logoff cleanup, server-as-peer and lower-link loss without tunnel recursion, tolerated SLI/WEN/unknown/out-of-phase messages, split GRE header");
    cu_host_shutdown();OSSL_PROVIDER_unload(legacy);OSSL_PROVIDER_unload(normal);return 0;
}
