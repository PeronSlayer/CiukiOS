/* The production bridge with driver/stack endpoints only replaced.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(e) do{if(!(e)){printf("FAIL frame line %u: %s\n",__LINE__,#e);abort();}}while(0)
volatile uint64_t g_ticks;
bool g_cpu_tsc;
static struct netif devices[2];
static net_input_fn input;
static unsigned transmits, stale, attached, inputs, entropy_samples;
static uint64_t first_entropy;
static bool busy, advance_tick;
static unsigned char received[NET_FRAME_MAX];
unsigned net_count(void){return 2;}
struct netif *net_get(unsigned i){return i<2 ? &devices[i] : NULL;}
/* fx-bootmap: lwip_handoff logs a refused allocation */
void klog(const char *fmt,...){(void)fmt;}
void kmutex_init(struct kmutex *m){memset(m,0,sizeof(*m));}
void kmutex_lock(struct kmutex *m){(void)m;}
void kmutex_unlock(struct kmutex *m){(void)m;}
void net_stack_entropy(uint64_t value){if(!entropy_samples)first_entropy=value;entropy_samples++;}
int net_stack_attach(unsigned i,const uint8_t mac[6],bool link){CHECK(i<2 && mac==devices[i].address && link);attached++;return 0;}
void net_set_input(net_input_fn fn,void *cookie){CHECK(!cookie);input=fn;}
void net_stack_link(unsigned i,bool up){CHECK(i<2);(void)up;}
void net_stack_input(unsigned i,const void *data,unsigned bytes){CHECK(i<2 && bytes<=NET_FRAME_MAX);memcpy(received,data,bytes);inputs++;}
int netif_transmit(struct netif *d,gen_t generation,const void *data,unsigned bytes)
{
    if(generation!=d->generation){stale++;return -ENODEV;}
    if(busy)return -16;
    CHECK(bytes==60);memcpy(received,data,bytes);transmits++;if(advance_tick)g_ticks++;return 0;
}
static unsigned watches;
void net_stack_watch(void){watches++;}
void netif_snapshot(struct netif *d,struct net_stats *out){*out=d->stats;}
#include "../../../src/kernel/net/lwip_handoff.c"
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    for(unsigned i=0;i<2;i++){devices[i].running=true;devices[i].generation=i+1;devices[i].link=NET_LINK_UP;}
    memcpy(devices[0].address,"\x02\x10\x20\x30\x40\x50",6);
    net_stack_driver_entropy();CHECK(entropy_samples==1 && first_entropy==UINT64_C(0x504030201002));
    net_stack_driver_start();CHECK(attached==2 && input);
    unsigned char frame[60];memset(frame,0x5a,sizeof(frame));
    for(unsigned i=0;i<NET_QUEUE_MAX;i++)CHECK(!net_stack_transmit(0,frame,60));
    CHECK(net_stack_transmit(0,frame,60)==-EAGAIN);memset(frame,0,sizeof(frame));
    busy=true;net_stack_driver_service();CHECK(!transmits);busy=false;
    net_stack_driver_service();CHECK(transmits==8 && received[0]==0x5a);
    net_stack_driver_service();CHECK(transmits==NET_QUEUE_MAX && !outgoing[0].count);
    CHECK(!net_stack_transmit(0,frame,60));devices[0].generation++;net_stack_driver_service();CHECK(stale==1 && !outgoing[0].count);
    CHECK(!net_stack_transmit(0,frame,60));devices[0].quarantined=true;net_stack_driver_service();CHECK(!outgoing[0].count);
    CHECK(net_stack_transmit(0,frame,60)==-ENETDOWN);devices[0].quarantined=false;
    unsigned committed=transmits;
    CHECK(!net_stack_transmit(0,frame,60));devices[0].config_epoch++;
    net_stack_driver_service();CHECK(transmits==committed && !outgoing[0].count);
    devices[0].administratively_down=true;CHECK(net_stack_transmit(0,frame,60)==-ENETDOWN);
    devices[0].administratively_down=false;
    input(&devices[1],frame,60,NULL);CHECK(inputs==1 && !received[0]);
    CHECK(net_stack_transmit(2,frame,60)==-EINVAL && net_stack_transmit(0,frame,1515)==-EINVAL);
    for(unsigned i=0;i<2;i++)for(unsigned n=0;n<8;n++)CHECK(!net_stack_transmit(i,frame,60));
    unsigned before=transmits;net_stack_driver_service();CHECK(transmits==before+16 && !outgoing[0].count && !outgoing[1].count);
    for(unsigned i=0;i<2;i++)CHECK(!net_stack_transmit(i,frame,60));
    before=transmits;advance_tick=true;net_stack_driver_service();CHECK(transmits==before+1 && outgoing[1].count==1);
    advance_tick=false;net_stack_driver_service();CHECK(!outgoing[1].count);
    /* f6-22: every service pass offers the stack a watch pass; the counters
     * the `[net]` records print are the driver's own. */
    CHECK(watches>=8);
    devices[1].stats=(struct net_stats){.rx_packets=5,.rx_errors=7,.rx_dropped=2,.tx_completed=9,.tx_errors=1};
    struct net_stack_counters c={0};net_stack_driver_counters(1,&c);
    CHECK(c.rx==5 && c.rx_errors==7 && c.dropped==2 && c.tx==9 && c.tx_errors==1 && !c.frames_in && !c.frames_out);
    c=(struct net_stack_counters){0};net_stack_driver_counters(2,&c);CHECK(!c.rx && !c.tx);
    puts("PASS f6-22 watch offered per service pass; driver counters for the [net] records");
    puts("PASS Amendment 1.9/10/11 two-NIC sixteen-frame/time budget, renamed lwIP ingress and primary MAC entropy");
    puts("PASS production copied bridge FIFO/full/backpressure/batch/stale generation/quarantine/ingress/bounds");return 0;
}
