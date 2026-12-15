/* Authored DHCP server at the NIC's wire boundary. Production lwIP owns
 * DHCP timers, parsing, ACD, address publication and the core task. */
#include "stack_peer.h"
#include "lwip/tcpip.h"
#include "lwip/dhcp.h"
#include "lwip/inet_chksum.h"
#include <ciuki/net_stack.h>
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
static uint8_t replies[16][1514];
static unsigned sizes[16],head,count,discover,request;
static uint64_t elapsed;
static unsigned get16(const uint8_t *p) {return (unsigned)p[0]*256+p[1];}
static void put16(uint8_t *p,unsigned n) {p[0]=n>>8;p[1]=n;}
static void put32(uint8_t *p,uint32_t n) {p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
void iso_peer_tx(const uint8_t *f,unsigned bytes)
{
    if(bytes<282 || get16(f+12)!=0x800 || f[23]!=17 || get16(f+36)!=67)return;
    const uint8_t *b=f+42;unsigned type=0;
    for(unsigned at=240;at+1<bytes-42 && b[at]!=255;) {
        unsigned option=b[at++];if(!option)continue;
        unsigned n=b[at++];if(n>bytes-42-at)break;
        if(option==53 && n==1)type=b[at];at+=n;
    }
    if(type!=1 && type!=3)return;
    if(type==1)discover++;else request++;
    assert(count<16);unsigned slot=(head+count++)%16;uint8_t *r=replies[slot];memset(r,0,1514);
    memset(r,255,6);memcpy(r+6,"\x02\x00\x00\x00\x00\x01",6);put16(r+12,0x800);
    uint8_t *ip=r+14;ip[0]=0x45;ip[8]=64;ip[9]=17;put32(ip+12,0xc0000201);put32(ip+16,0xffffffff);
    uint8_t *reply=r+42;reply[0]=2;reply[1]=1;reply[2]=6;memcpy(reply+4,b+4,4);
    put32(reply+16,0xc0000264);memcpy(reply+28,b+28,16);put32(reply+236,0x63825363);
    const uint8_t options[]={53,1,0,54,4,192,0,2,1,1,4,255,255,255,0,3,4,192,0,2,1,
        6,4,192,0,2,1,51,4,0,0,0,120,58,4,0,0,0,60,59,4,0,0,0,90,255};
    memcpy(reply+240,options,sizeof(options));reply[242]=type==1?2:5;
    unsigned payload=240+sizeof(options);put16(ip+2,28+payload);
    uint16_t checksum=inet_chksum(ip,20);memcpy(ip+10,&checksum,2);
    put16(r+34,67);put16(r+36,68);put16(r+38,8+payload);sizes[slot]=42+payload;
}
unsigned iso_peer_rx(uint8_t *out) {if(!count)return 0;unsigned n=sizes[head];memcpy(out,replies[head],n);head=(head+1)%16;count--;return n;}
unsigned iso_peer_discovers(void) {return discover;}
unsigned iso_peer_requests(void) {return request;}
/* Unrelated consumers (socket/PPP/control services) are outside this fixture.
 * Nothing replaces the production Ethernet handoff or DHCP implementation. */
int socket_buffers_reserve(void) {return 0;}
int cu_socket_boot_ready(void) {return 1;}
int cu_sockets_init(void) {return 0;}
int net_control_init(void) {return 0;}
int net_ppp_init(void) {return 0;}
void ciuki_resolver_counts(unsigned *a,unsigned *b) {*a=*b=0;}
void ciuki_sockets_address_lost(uint32_t a) {(void)a;}
void ciuki_tcp_records(void) {}
void ciuki_dns_servers_changed(void) {}
void net_stack_driver_start(void);
static void barrier(void *p) {(void)p;}
void iso_stack_barrier(void) {assert(tcpip_callback_wait(barrier,NULL)==ERR_OK);}
extern void cu_host_clock_offset(uint64_t);
extern void cu_host_shutdown(void);
void iso_stack_begin(void) {assert(!net_stack_init());net_stack_driver_start();iso_stack_barrier();}
void iso_stack_tick(unsigned ms) {elapsed+=ms;cu_host_clock_offset(elapsed);struct timespec t={0,1000000};nanosleep(&t,NULL);iso_stack_barrier();}
uint32_t iso_stack_address(void) {uint32_t a;net_stack_address(0,&a);return a;}
static void expire(void *p) {(void)p;dhcp_coarse_tmr();}
void iso_stack_expire(void) {assert(tcpip_callback_wait(expire,NULL)==ERR_OK);}
void iso_stack_finish(void) {cu_host_shutdown();}
