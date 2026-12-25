/* Independent RFC 1661/1662/1334/1332 peer, actual production serial adapter
 * and pinned lwIP. No Linux networking. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/com.h>
#include <ciuki/security.h>
#include "lwip/tcpip.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include "lwip/dns.h"
#include "lwip/api.h"
#include "lwip/udp.h"
#include "../../../src/kernel/net/lwip/dialup.h"
#include <assert.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <openssl/evp.h>
#include <openssl/provider.h>
#include "mppc_ref.h"
#include <ciuki/boot_buffers.h>   /* lwip_buffers_reserve (fx-bootmap3) */
static int entropy_unavailable;
int entropy_get(void *p,size_t n) {return entropy_unavailable || getrandom(p,n,0)!=(ssize_t)n ? -EAGAIN : 0;}
struct security_subject {struct ciuki_credential c;_Atomic int refs;_Atomic bool live;};
static struct security_subject owner={.c={.uid=10,.session_id=4},.live=true};
static struct security_subject other={.c={.uid=11,.session_id=5},.live=true};
int security_subject_get(struct security_subject *s) {if(!s->live)return -EACCES;s->refs++;return 0;}
void security_subject_put(struct security_subject *s) {s->refs--;}
bool security_subject_live(const struct security_subject *s) {return s && s->live;}
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) {return s ? &s->c : NULL;}
void ciuki_stack_dhcp_dns(struct netif *n,unsigned i,uint32_t a) {(void)n;(void)i;(void)a;}
void ciuki_dns_servers_changed(void) {}
void ciuki_stack_dhcp_begin(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_commit(struct netif *n) {(void)n;}
void ciuki_stack_dhcp_option(struct netif *n,unsigned t,unsigned o,unsigned l,const struct pbuf *p,unsigned a) {(void)n;(void)t;(void)o;(void)l;(void)p;(void)a;}
static pthread_mutex_t serial=PTHREAD_MUTEX_INITIALIZER;
static uint8_t rx[65536],packet[4096];static unsigned ri,rn,pn,escaped;
static unsigned auth_mode,challenge_sent,chap_responses,ccp_sent,encrypted_frames,tx_blocked,flood_mode,dropped;
static unsigned noise_state=7;static unsigned rnd_next(void) {noise_state=noise_state*1103515245u+12345u;return noise_state>>9;}
static unsigned data_frames;static struct netif *old_route;
/* fx-gap61 NW-11: MPPC (RFC 2118) peer state: independent reference codec,
 * the client side counters it verified, and the faults the test injects. */
static unsigned compress_mode,mppc_in_cc,mppc_out_cc,mppc_frames,mppc_compressed,mppc_flushed,mppc_restarts,mppc_resets,mppc_resetreqs,mppc_flush_next,mppc_skip_cc,mppc_noise;
static struct mref mppc_rd,mppc_re;static uint8_t mppc_last[4096];static unsigned mppc_last_n;
static unsigned lease,closed,modem,ppp_mode,auth,ip,frames,bad_auth,hold,short_write=7;
static uint16_t crc(const uint8_t *b,unsigned n) {uint16_t c=0xffff;while(n--) {c^=*b++;for(unsigned i=0;i<8;i++)c=c&1 ? (uint16_t)((c>>1)^0x8408) : c>>1;}return c;}
static void enqueue(uint8_t b) {assert(rn<sizeof(rx));rx[(ri+rn++)%sizeof(rx)]=b;}
static void frame(unsigned proto,const uint8_t *p,unsigned n)
{
    uint8_t b[4096]={255,3,(uint8_t)(proto>>8),(uint8_t)proto};if(n)memcpy(b+4,p,n);n+=4;
    unsigned f=(unsigned)crc(b,n)^0xffffu;b[n++]=(uint8_t)f;b[n++]=(uint8_t)(f>>8);
    enqueue(0x7e);
    for(unsigned i=0;i<n;i++) {if(b[i]<32 || b[i]==0x7d || b[i]==0x7e) {enqueue(0x7d);enqueue(b[i]^32);}else enqueue(b[i]);}
    enqueue(0x7e);
}
static void reply(unsigned proto,uint8_t code,uint8_t id,const uint8_t *p,unsigned n)
{uint8_t b[4096]={code,id,(uint8_t)((n+4)>>8),(uint8_t)(n+4)};if(n)memcpy(b+4,p,n);frame(proto,b,n+4);}
static const uint8_t challenge[16]={0x5b,0x5d,0x7c,0x7d,0x7b,0x3f,0x2f,0x3e,0x3c,0x2c,0x60,0x21,0x32,0x26,0x26,0x28};
static void digest(const char *name,const void *data,unsigned n,uint8_t *out)
{EVP_MD *md=EVP_MD_fetch(NULL,name,NULL);assert(md && EVP_Digest(data,n,out,NULL,md,NULL));EVP_MD_free(md);}
static void des_key(const uint8_t *seven,uint8_t key[8])
{
    key[0]=seven[0]&0xfe;key[1]=(uint8_t)((seven[0]<<7)|(seven[1]>>1))&0xfe;key[2]=(uint8_t)((seven[1]<<6)|(seven[2]>>2))&0xfe;
    key[3]=(uint8_t)((seven[2]<<5)|(seven[3]>>3))&0xfe;key[4]=(uint8_t)((seven[3]<<4)|(seven[4]>>4))&0xfe;key[5]=(uint8_t)((seven[4]<<3)|(seven[5]>>5))&0xfe;
    key[6]=(uint8_t)((seven[5]<<2)|(seven[6]>>6))&0xfe;key[7]=(uint8_t)(seven[6]<<1)&0xfe;
}
static void verify_chap(const uint8_t *p,unsigned n)
{
    assert(p[0]==2 && p[1]==31);uint8_t data[160],result[32];unsigned value=auth_mode==1 ? 16 : 49;
    assert(n==9+value && p[4]==value && !memcmp(p+5+value,"user",4));
    if(auth_mode==1) {data[0]=31;memcpy(data+1,"secret",6);memcpy(data+7,challenge,16);digest("MD5",data,23,result);assert(!memcmp(p+5,result,16));reply(0xc223,3,31,(const uint8_t *)"OK",2);}
    else {
        const uint8_t unicode[]={'s',0,'e',0,'c',0,'r',0,'e',0,'t',0};uint8_t hash[21]={0},hashhash[16],challenge_hash[20],expected[24];
        digest("MD4",unicode,sizeof(unicode),hash);digest("MD4",hash,16,hashhash);
        memcpy(data,p+5,16);memcpy(data+16,challenge,16);memcpy(data+32,"user",4);digest("SHA1",data,36,challenge_hash);
        EVP_CIPHER *cipher=EVP_CIPHER_fetch(NULL,"DES-ECB",NULL);assert(cipher);
        for(unsigned i=0;i<3;i++) {uint8_t key[8];des_key(hash+7*i,key);EVP_CIPHER_CTX *ctx=EVP_CIPHER_CTX_new();int done;assert(ctx && EVP_EncryptInit_ex2(ctx,cipher,key,NULL,NULL) && EVP_CIPHER_CTX_set_padding(ctx,0) && EVP_EncryptUpdate(ctx,expected+8*i,&done,challenge_hash,8) && done==8);EVP_CIPHER_CTX_free(ctx);}
        EVP_CIPHER_free(cipher);assert(!memcmp(p+29,expected,24));for(unsigned i=21;i<29;i++)assert(!p[i]);assert(!p[53]);
        static const char magic1[]="Magic server to client signing constant",magic2[]="Pad to make it do more than one iteration";
        memcpy(data,hashhash,16);memcpy(data+16,expected,24);memcpy(data+40,magic1,sizeof(magic1)-1);digest("SHA1",data,40+sizeof(magic1)-1,result);
        memcpy(data,result,20);memcpy(data+20,challenge_hash,8);memcpy(data+28,magic2,sizeof(magic2)-1);digest("SHA1",data,28+sizeof(magic2)-1,result);
        uint8_t success[42]={'S','='};const char *hex="0123456789ABCDEF";for(unsigned i=0;i<20;i++) {success[2+2*i]=(uint8_t)hex[result[i]>>4];success[3+2*i]=(uint8_t)hex[result[i]&15];}
        reply(0xc223,3,31,success,sizeof(success));
    }
    chap_responses++;
}
static void mppc_send(unsigned proto,const uint8_t *data,unsigned n);
static void ip_in(const uint8_t *p,unsigned n)
{
    assert(n>=28 && p[0]==0x45 && p[9]==17 && !memcmp(p+16,"\x0a\0\0\1",4));
    if(p[22]==0 && p[23]==9) {assert(n-28<=sizeof(mppc_last));memcpy(mppc_last,p+28,n-28);mppc_last_n=n-28;mppc_noise++;return;}  /* discard service */
    assert(n>=32 && p[22]==0 && p[23]==7 && !memcmp(p+28,"ping",4));uint8_t r[32];memcpy(r,p,32);
    memcpy(r+12,p+16,4);memcpy(r+16,p+12,4);memcpy(r+20,p+22,2);memcpy(r+22,p+20,2);memcpy(r+28,"pong",4);
    r[10]=r[11]=r[26]=r[27]=0;unsigned sum=0;for(unsigned i=0;i<20;i+=2)sum+=((unsigned)r[i]<<8)|r[i+1];while(sum>>16)sum=(sum&65535)+(sum>>16);sum=~sum;r[10]=(uint8_t)(sum>>8);r[11]=(uint8_t)sum;
    if(compress_mode)mppc_send(0x21,r,32);else frame(0x21,r,32);
    data_frames++;
}
/* One RFC 2118 frame from the peer: the protocol (PFC form), reference
 * encoder, A/B/C bits and the coherency count. */
static void mppc_send(unsigned proto,const uint8_t *data,unsigned n)
{
    uint8_t plain[2048],out[2300],b[2300];unsigned k=0;assert(n<sizeof(plain)-2);
    if(proto<0x100)plain[k++]=(uint8_t)proto;else {plain[k++]=(uint8_t)(proto>>8);plain[k++]=(uint8_t)proto;}
    memcpy(plain+k,data,n);k+=n;
    unsigned flags=0;
    if(mppc_flush_next) {mref_flush(&mppc_re);flags|=0x80;mppc_flush_next=0;}
    int restart;unsigned elen=mref_encode(&mppc_re,plain,k,out,&restart);
    unsigned cc=mppc_out_cc;mppc_out_cc=(mppc_out_cc+1)&0xfff;
    if(mppc_skip_cc) {cc=(cc+mppc_skip_cc)&0xfff;mppc_out_cc=(cc+1)&0xfff;mppc_skip_cc=0;}
    if(elen<k) {flags|=0x20|(restart?0x40:0);b[0]=(uint8_t)(flags|(cc>>8));b[1]=(uint8_t)cc;memcpy(b+2,out,elen);frame(0xfd,b,2+elen);}
    else {mppc_flush_next=1;b[0]=(uint8_t)(flags|(cc>>8));b[1]=(uint8_t)cc;memcpy(b+2,plain,k);frame(0xfd,b,2+k);}  /* expanded: sent as it is, history flushed */
}
static void peer(void)
{
    if(!pn)return;
    if(pn<6 || crc(packet,pn)!=0xf0b8) {dropped++;return;}unsigned at=0;
    if(packet[0]==255) {assert(packet[1]==3);at=2;}
    unsigned proto=packet[at++];if(!(proto&1))proto=proto*256+packet[at++];
    unsigned n=pn-at-2;const uint8_t *p=packet+at;frames++;
    if(hold)return;
    if(proto==0x21 && flood_mode)return;
    if(proto==0x21) {assert(!compress_mode);ip_in(p,n);}
    else if(proto==0xc021 && n>=4) {
        if(p[0]==1) {reply(proto,2,p[1],p+4,n-4);if(!auth) {uint8_t options[]={3,5,0xc2,0x23,auth_mode==1 ? 5 : 0x81};if(!auth_mode) {options[1]=4;options[2]=0xc0;}reply(proto,1,77,options,auth_mode ? 5 : 4);auth=1;}}
        else if(p[0]==2 && p[1]==77 && auth_mode && !challenge_sent) {uint8_t c[23]={16};memcpy(c+1,challenge,16);memcpy(c+17,"SERVER",6);reply(0xc223,1,31,c,23);challenge_sent=1;}
        else if(p[0]==5)reply(proto,6,p[1],NULL,0);
    } else if(proto==0xfd && compress_mode) {
        /* RFC 2118 3.1: A flushed, B restart, C compressed, D zero; the count follows the frames. */
        assert(n>=3 && !(p[0]&0x10));unsigned cc=((unsigned)(p[0]&15)<<8)|p[1];mppc_frames++;
        if(p[0]&0x80) {mref_flush(&mppc_rd);mppc_flushed++;mppc_in_cc=cc;}
        assert(cc==mppc_in_cc);mppc_in_cc=(cc+1)&0xfff;
        if(p[0]&0x40) {mref_restart(&mppc_rd);mppc_restarts++;}
        uint8_t *d;unsigned dn;
        if(p[0]&0x20) {int r=mref_decode(&mppc_rd,p+2,n-2,&d);assert(r>0);dn=(unsigned)r;mppc_compressed++;}
        else {d=(uint8_t *)p+2;dn=n-2;}
        assert(dn>=22);unsigned used=(d[0]&1)?1:2;assert(d[0]&1 ? d[0]==0x21 : (d[0]==0 && d[1]==0x21));
        if(!flood_mode)ip_in(d+used,dn-used);
    } else if(proto==0xfd) {assert(auth_mode==3 && n>=35 && (p[0]&0x10));encrypted_frames++;}
    else if(proto==0xc223 && n>=4)verify_chap(p,n);
    else if(proto==0xc023 && n>=6 && p[0]==1) {
        assert(p[4]==4 && !memcmp(p+5,"user",4));
        assert(p[9]==6 && !memcmp(p+10,"secret",6));
        const uint8_t msg[]={2,'O','K'};reply(proto,bad_auth ? 3 : 2,p[1],msg,sizeof(msg));
    } else if(proto==0x8021 && n>=4 && p[0]==1) {
        uint8_t desired[64];unsigned used=0;bool needs=false;
        for(unsigned i=4;i+2<=n;i+=p[i+1]) {
            assert(p[i+1]>=2 && i+p[i+1]<=n);
            if(p[i]==3 || p[i]==129 || p[i]==131) {
                assert(p[i+1]==6);desired[used++]=p[i];desired[used++]=6;
                const uint8_t local[]={10,0,0,2},dns1[]={10,0,0,53},dns2[]={10,0,0,54};
                const uint8_t *v=p[i]==3 ? local : p[i]==129 ? dns1 : dns2;
                memcpy(desired+used,v,4);used+=4;if(memcmp(p+i+2,v,4))needs=true;
            }
        }
        if(needs)reply(proto,3,p[1],desired,used);else reply(proto,2,p[1],p+4,n-4);
        if(!ip) {const uint8_t addr[]={3,6,10,0,0,1};reply(proto,1,78,addr,sizeof(addr));ip=1;}
    } else if(proto==0x80fd && n>=4 && p[0]==1) {
        if(auth_mode==3) {assert(n==10 && p[4]==18 && p[5]==6 && (p[9]&64));reply(proto,2,p[1],p+4,n-4);
            if(!ccp_sent) {const uint8_t options[]={18,6,1,0,0,64};reply(proto,1,79,options,sizeof(options));ccp_sent=1;}}
        else if(compress_mode) {
            /* MPPC alone: the C bit, stateful (H clear), no encryption bits (RFC 2118 sec. 2, RFC 3078 sec. 3). */
            assert(n==10 && p[4]==18 && p[5]==6 && !p[6] && !p[7] && !p[8] && p[9]==1);reply(proto,2,p[1],p+4,n-4);
            if(!ccp_sent) {const uint8_t options[]={18,6,0,0,0,1};reply(proto,1,79,options,sizeof(options));ccp_sent=1;mref_flush(&mppc_rd);mref_flush(&mppc_re);mppc_in_cc=mppc_out_cc=0;}}
        else reply(proto,n==4 ? 2 : 4,p[1],p+4,n-4);
    } else if(proto==0x80fd && n==4 && p[0]==14 && compress_mode) {
        /* The client asks for a reset: acknowledge and flush before the next frame. */
        mppc_resetreqs++;reply(proto,15,p[1],NULL,0);mppc_flush_next=1;
    } else if(proto==0x80fd && n==4 && p[0]==15) {
        mppc_resets++;
    }
}
int com_lease_open(unsigned i,unsigned kind,uint32_t id,uint32_t *g,const char **reason)
{(void)id;(void)reason;assert(i==1 && kind==CIUKI_COM_OWNER_NATIVE);pthread_mutex_lock(&serial);int e=lease ? -EBUSY : 0;if(!e) {*g=lease=++closed;ri=rn=pn=escaped=auth=ip=ppp_mode=challenge_sent=ccp_sent=0;mppc_frames=mppc_compressed=mppc_flushed=mppc_restarts=mppc_resets=mppc_resetreqs=mppc_flush_next=mppc_noise=0;}pthread_mutex_unlock(&serial);return e;}
void com_close(unsigned i,uint32_t g) {(void)i;assert(g==lease);pthread_mutex_lock(&serial);lease=0;pthread_mutex_unlock(&serial);}
int com_control(unsigned i,uint32_t g,uint32_t op,void *v,unsigned size,bool write)
{
    (void)i;(void)size;(void)write;assert(g==lease);
    if(op==COM_SET_MODEM)modem=((struct ciuki_com_modem *)v)->outputs;
    else if(op==COM_SET_LINE)assert(((struct ciuki_com_line *)v)->data_bits==8);
    else if(op==COM_GET_STATUS) {struct ciuki_com_status *s=v;s->modem=0x80;s->errors=0;}
    else assert(0);return 0;
}
int com_transfer(unsigned i,uint32_t g,void *bytes,unsigned n,bool write)
{
    (void)i;assert(g==lease);pthread_mutex_lock(&serial);uint8_t *b=bytes;unsigned count=n;
    if(write) {
        if(tx_blocked) {pthread_mutex_unlock(&serial);return -EAGAIN;}
        if(count>short_write)count=short_write;
        static char line[128];static unsigned ln;
        for(unsigned j=0;j<count;j++) {
            uint8_t c=b[j];
            if(!ppp_mode) {line[ln++]=(char)c;assert(ln<sizeof(line));if(c=='\r') {line[ln]=0;const char *r=!strncmp(line,"ATDT",4) ? "CONNECT 57600\r\n" : "OK\r\n";for(;*r;r++)enqueue((uint8_t)*r);if(!strncmp(line,"ATDT",4))ppp_mode=1;ln=0;}}
            else if(c==0x7e) {peer();pn=escaped=0;}
            else if(c==0x7d)escaped=1;
            else {assert(pn<sizeof(packet));packet[pn++]=escaped ? c^32 : c;escaped=0;}
        }
    } else {
        if(count>rn)count=rn;if(count>3)count=3;/* Arbitrary receive fragmentation. */
        for(unsigned j=0;j<count;j++) {b[j]=rx[ri];ri=(ri+1)%sizeof(rx);rn--;}
    }
    pthread_mutex_unlock(&serial);return count ? (int)count : -EAGAIN;
}
static void route_setup(void *unused) {(void)unused;old_route=netif_default;ip_addr_t a;ip_addr_set_ip4_u32(&a,0x350200c0);dns_setserver(0,&a);}
static void route_check(void *active) {assert(active ? netif_default && netif_default!=old_route : netif_default==old_route);if(!active)assert(ip4_addr_get_u32(ip_2_ip4(dns_getserver(0)))==0x350200c0);}
static void payload(void)
{
    struct netconn *c=netconn_new(NETCONN_UDP);assert(c);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,0x0100000a);assert(netconn_connect(c,&peer,7)==ERR_OK);
    struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,"ping",4)==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);
    netconn_set_nonblocking(c,1);uint64_t end=cu_now()+3000;err_t e;do {e=netconn_recv(c,&b);if(e==ERR_OK)break;assert(e==ERR_WOULDBLOCK);cu_sleep(5);}while(cu_now()<end);
    char out[4];assert(e==ERR_OK && netbuf_len(b)==4 && netbuf_copy(b,out,4)==4 && !memcmp(out,"pong",4) && data_frames);netbuf_delete(b);assert(netconn_delete(c)==ERR_OK);
}
/* Datagram to the peer's discard port: incompressible noise expands under MPPC. */
static uint8_t noise_bytes[300];
static void send_noise(void)
{
    struct netconn *c=netconn_new(NETCONN_UDP);assert(c);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,0x0100000a);assert(netconn_connect(c,&peer,9)==ERR_OK);
    for(unsigned i=0;i<sizeof(noise_bytes);i++)noise_bytes[i]=(uint8_t)(0x80|rnd_next());
    struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,noise_bytes,sizeof(noise_bytes))==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);assert(netconn_delete(c)==ERR_OK);
}
static void wait_noise(unsigned want)
{uint64_t end=cu_now()+3000;while(mppc_noise<want && cu_now()<end)cu_sleep(5);assert(mppc_noise==want && mppc_last_n==sizeof(noise_bytes) && !memcmp(mppc_last,noise_bytes,sizeof(noise_bytes)));}
static void encrypted_send(void *unused)
{
    (void)unused;ip_addr_t peer;ip_addr_set_ip4_u32(&peer,0x0100000a);struct udp_pcb *u=udp_new();struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,4,PBUF_RAM);
    assert(u && p && pbuf_take(p,"ping",4)==ERR_OK && udp_sendto(u,p,&peer,7)==ERR_OK);pbuf_free(p);udp_remove(u);
}
static void congest_core(void *unused)
{
    (void)unused;ip_addr_t peer;ip_addr_set_ip4_u32(&peer,0x0100000a);
    struct udp_pcb *u=udp_new();struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,4,PBUF_RAM);assert(u && p && pbuf_take(p,"ping",4)==ERR_OK);
    unsigned refused=0;for(unsigned i=0;i<400;i++) {err_t e=udp_sendto(u,p,&peer,7);if(e) {assert(e==ERR_IF);refused++;}}
    assert(refused);pbuf_free(p);udp_remove(u);
}
static struct ciuki_dialup get(void);
static void congestion(void)
{
    assert(!dropped);flood_mode=tx_blocked=1;assert(tcpip_callback_wait(congest_core,NULL)==ERR_OK);tx_blocked=0;
    struct ciuki_dialup r=get();uint32_t last=r.transmitted;uint64_t stable=cu_now(),end=stable+10000;
    do {cu_sleep(20);r=get();assert(r.state==CIUKI_DUN_CONNECTED);if(r.transmitted!=last) {last=r.transmitted;stable=cu_now();}}while(cu_now()<end && cu_now()-stable<300);
    assert(cu_now()<end);flood_mode=0;payload();
}
static sys_sem_t initialized;
static void ready(void *unused) {(void)unused;sys_sem_signal(&initialized);}
static struct ciuki_dialup get(void) {struct ciuki_dialup r={.version=1,.size=sizeof(r)};assert(!net_dialup_control(CIUKI_DUN_GET,&r,&owner));assert(!r.password[0]);return r;}
static struct ciuki_dialup wait_state(unsigned want)
{uint64_t end=cu_now()+5000;struct ciuki_dialup r;do {r=get();if(r.state==want)return r;if(r.state==4 && want!=4)break;cu_sleep(5);}while(cu_now()<end);fprintf(stderr,"state %u wanted %u error %d frames %u auth %u ip %u\n",r.state,want,r.error,frames,auth,ip);assert(0);return r;}
static void connect_now(void)
{struct ciuki_dialup r=get();r.port=1;r.baud=57600;r.flags=CIUKI_DUN_DEFAULT_ROUTE|(auth_mode ? CIUKI_DUN_ENCRYPTED_PASSWORD : 0)|(auth_mode==3 ? CIUKI_DUN_ENCRYPT_DATA : 0)|(compress_mode ? CIUKI_DUN_COMPRESS : 0);strcpy(r.phone,"5551234");strcpy(r.user,"user");strcpy(r.password,"secret");assert(!net_dialup_control(CIUKI_DUN_CONNECT,&r,&owner));assert(!r.password[0]);}
int main(void)
{
    OSSL_PROVIDER *normal=OSSL_PROVIDER_load(NULL,"default"),*legacy=OSSL_PROVIDER_load(NULL,"legacy");assert(normal && legacy);
    assert(!lwip_buffers_reserve());   /* fx-bootmap3: kmain's lwIP pools/sync backing first */
    assert(sys_sem_new(&initialized,0)==ERR_OK);assert(!cu_workspace_init());tcpip_init(ready,NULL);assert(sys_arch_sem_wait(&initialized,2000)!=SYS_ARCH_TIMEOUT);sys_sem_free(&initialized);
    assert(tcpip_callback_wait(route_setup,NULL)==ERR_OK);assert(!net_dialup_init());struct ciuki_dialup r=get();r.port=1;r.baud=57600;strcpy(r.phone,"123\rATZ");assert(net_dialup_control(CIUKI_DUN_CONNECT,&r,&owner)==-EINVAL);
    entropy_unavailable=1;connect_now();r=wait_state(CIUKI_DUN_FAILED);assert(r.error==-EAGAIN && !lease && !owner.refs);entropy_unavailable=0;
    connect_now();r=wait_state(CIUKI_DUN_CONNECTED);assert(r.address==0x0200000a && r.dns[0]==0x3500000a && r.peer==0x0100000a);assert(r.received && r.transmitted && frames>3);
    assert(tcpip_callback_wait(route_check,(void *)1)==ERR_OK);payload();congestion();
    assert(net_dialup_control(CIUKI_DUN_GET,&r,&other)==-EACCES);
    other.c.uid=owner.c.uid;assert(net_dialup_control(CIUKI_DUN_GET,&r,&other)==-EACCES);other.c.uid=11;other.c.session_id=owner.c.session_id;assert(net_dialup_control(CIUKI_DUN_GET,&r,&other)==-EACCES);other.c.session_id=5;
    assert(net_dialup_busy()==-EBUSY);
    struct ciuki_dialup stale=r;stale.generation--;assert(net_dialup_control(CIUKI_DUN_DISCONNECT,&stale,&owner)==-EAGAIN);
    assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));wait_state(CIUKI_DUN_OFFLINE);assert(tcpip_callback_wait(route_check,NULL)==ERR_OK);assert(!owner.refs && !lease && !modem && !net_dialup_busy());
    struct ciuki_dialup private={.version=1,.size=sizeof(private)};assert(!net_dialup_control(CIUKI_DUN_GET,&private,&other) && !private.phone[0] && !private.user[0] && !private.received);
    bad_auth=1;connect_now();r=wait_state(CIUKI_DUN_FAILED);assert(r.error==-EACCES && !lease && !owner.refs);bad_auth=0;
    for(auth_mode=1;auth_mode<=2;auth_mode++) {connect_now();r=wait_state(CIUKI_DUN_CONNECTED);payload();assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));wait_state(CIUKI_DUN_OFFLINE);}assert(chap_responses==2);
    auth_mode=3;connect_now();r=wait_state(CIUKI_DUN_CONNECTED);assert(ccp_sent && tcpip_callback_wait(encrypted_send,NULL)==ERR_OK);
    uint64_t encrypted_end=cu_now()+3000;while(!encrypted_frames && cu_now()<encrypted_end)cu_sleep(5);assert(encrypted_frames && chap_responses==3);
    assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));wait_state(CIUKI_DUN_OFFLINE);auth_mode=0;
    /* NW-11: MPPC alone (software compression, RFC 2118) against the independent reference codec. */
    compress_mode=1;mref_flush(&mppc_rd);mref_flush(&mppc_re);
    connect_now();r=wait_state(CIUKI_DUN_CONNECTED);assert(ccp_sent);
    for(unsigned i=0;i<40;i++)payload();
    assert(mppc_frames>=40 && mppc_compressed>=30 && !mppc_flushed);
    send_noise();wait_noise(1);                       /* expands: sent uncompressed, history flushed */
    payload();payload();assert(mppc_flushed==1);      /* the next frame carries A and still decodes */
    pthread_mutex_lock(&serial);reply(0x80fd,14,99,NULL,0);pthread_mutex_unlock(&serial);   /* peer Reset-Request */
    payload();payload();assert(mppc_flushed==2 && mppc_resets>=1);
    pthread_mutex_lock(&serial);mppc_skip_cc=2;pthread_mutex_unlock(&serial);              /* lost frames: Reset-Request and resynchronisation */
    {struct netconn *c=netconn_new(NETCONN_UDP);ip_addr_t peer;ip_addr_set_ip4_u32(&peer,0x0100000a);assert(c && netconn_connect(c,&peer,7)==ERR_OK);
     struct netbuf *b=netbuf_new();assert(b && netbuf_ref(b,"ping",4)==ERR_OK && netconn_send(c,b)==ERR_OK);netbuf_delete(b);
     uint64_t t=cu_now()+3000;while(!mppc_resetreqs && cu_now()<t)cu_sleep(5);assert(mppc_resetreqs==1);netconn_delete(c);}
    payload();payload();assert(mppc_flushed==2);   /* our own compressor was not asked to reset */
    r=get();assert(r.state==CIUKI_DUN_CONNECTED);
    assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));wait_state(CIUKI_DUN_OFFLINE);compress_mode=0;
    hold=1;connect_now();r=wait_state(CIUKI_DUN_NEGOTIATING);owner.live=false;
    uint64_t end=cu_now()+15000;while(net_dialup_busy() && cu_now()<end)cu_sleep(5);assert(!net_dialup_busy() && !lease && !owner.refs);
    owner.live=true;hold=0;connect_now();r=wait_state(CIUKI_DUN_CONNECTED);assert(!net_dialup_control(CIUKI_DUN_DISCONNECT,&r,&owner));wait_state(CIUKI_DUN_OFFLINE);
    puts("PASS actual lwIP PPP/COM: fragmented modem/LCP/PAP/CHAP-MD5/MS-CHAPv2/CCP-MPPE/CCP-MPPC (RFC 2118 reference peer: A/B/C bits, expansion, Reset-Request/Ack, lost frames)/IPCP/IP payload/DNS/route, bad-password, serial congestion recovery, cancel, stale/session/lease and revoked-subject cleanup");
    cu_host_shutdown();OSSL_PROVIDER_unload(legacy);OSSL_PROVIDER_unload(normal);return 0;
}
