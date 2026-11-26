/* Real compatibility-core ownership and cancellation, including fault paths.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/kernel/drivers/netlinux/core.h"

static unsigned checks;
#define T(x) do {checks++;assert(x);} while(0)
static uint8_t arena[6*4096];
static struct nlc_owner owner;
static void fresh(void) {T(!nlc_owner_init(&owner,arena,0x12345000,sizeof(arena)));}

static unsigned calls,mode;
static int poller(struct nlc_napi *n,int budget)
{
    calls++;
    T(n->running && owner.in_callback==1);
    T(nlc_napi_poll(n,1)==-16);
    if(mode==0) {T(budget==4);return budget;}
    if(mode==1) {T(budget==4);T(nlc_napi_complete(n,1));return 1;}
    if(mode==2) {T(!budget);T(!nlc_napi_complete(n,0));return 0;}
    if(mode==3) {
        T(nlc_napi_disable(n)==-16);T(!nlc_napi_schedule(n));return 0;
    }
    if(mode==4) {T(nlc_owner_stop(n->owner)==-16);return 0;}
    return budget+1;
}
static void napi_tests(void)
{
    fresh();struct nlc_napi n={0};
    T(!nlc_napi_add(&owner,&n,poller,4));T(!nlc_napi_schedule(&n));
    T(nlc_napi_add(&owner,&n,poller,4)==-16);
    T(!nlc_napi_poll(&n,1));T(!nlc_napi_enable(&n));
    T(nlc_napi_enable(&n)==-16);T(nlc_napi_schedule(&n));T(!nlc_napi_schedule(&n));
    mode=0;calls=0;T(nlc_napi_poll(&n,64)==4);T(n.scheduled && calls==1);
    mode=2;T(!nlc_napi_poll(&n,0));T(n.scheduled);
    mode=1;T(nlc_napi_poll(&n,64)==1);T(!n.scheduled);
    T(!nlc_napi_poll(&n,1));T(calls==3);
    T(nlc_napi_schedule(&n));mode=3;T(!nlc_napi_poll(&n,1));
    T(!n.enabled && !n.scheduled && !n.running);
    T(!nlc_napi_enable(&n));T(nlc_napi_schedule(&n));
    mode=4;T(!nlc_napi_poll(&n,1));T(owner.stopping && !owner.in_callback);
    T(nlc_napi_enable(&n)==-19);T(!nlc_owner_restart(&owner));
    T(!nlc_napi_enable(&n));T(!n.scheduled);T(nlc_napi_schedule(&n));
    mode=5;T(nlc_napi_poll(&n,1)==-5);T(owner.fault);
    T(!nlc_napi_poll(&n,1));T(nlc_owner_restart(&owner)==-5);
    T(!nlc_napi_remove(&n));T(!n.owner);
}

static struct nlc_callback a,b,replacement;
static unsigned callback_mode;
static void callback(struct nlc_callback *c)
{
    calls++;
    T(c->running && owner.in_callback==1);
    T(!nlc_dispatch(&owner,1000,16));
    if(callback_mode==0)T(!nlc_callback_schedule(c,100));
    if(callback_mode==1) {
        T(nlc_callback_cancel(c)==-16);T(nlc_callback_remove(c)==-16);
        T(nlc_callback_schedule(c,0)==-19);
    }
    if(callback_mode==2) {
        T(!nlc_callback_remove(&b));
        T(!nlc_callback_init(&owner,&replacement,callback));
        T(!nlc_callback_schedule(&replacement,0));
    }
    if(callback_mode==3)T(nlc_owner_stop(&owner)==-16);
    if(callback_mode==4) {
        T(!nlc_callback_remove(&b));
        T(!nlc_callback_init(&owner,&b,callback));
        T(!nlc_callback_schedule(&b,0));
    }
}
static void callback_tests(void)
{
    fresh();memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));calls=0;callback_mode=0;
    T(!nlc_callback_init(&owner,&a,callback));
    T(nlc_callback_init(&owner,&a,callback)==-16);
    T(!nlc_callback_schedule(&a,100));T(!nlc_dispatch(&owner,99,16));
    T(nlc_dispatch(&owner,100,16)==1);T(calls==1 && a.pending);
    T(nlc_dispatch(&owner,100,16)==1);T(calls==2);
    callback_mode=1;T(nlc_dispatch(&owner,100,16)==1);T(!a.pending && a.disabled);
    T(!nlc_dispatch(&owner,100,16));T(!nlc_callback_remove(&a));
    T(!nlc_callback_init(&owner,&a,callback));T(!nlc_callback_init(&owner,&b,callback));
    T(!nlc_callback_schedule(&a,0));T(!nlc_callback_schedule(&b,0));
    callback_mode=2;T(nlc_dispatch(&owner,0,16)==1);T(replacement.pending);
    callback_mode=1;T(nlc_dispatch(&owner,0,16)==1);
    T(!nlc_callback_remove(&replacement));T(!nlc_callback_remove(&a));
    T(!nlc_callback_init(&owner,&a,callback));T(!nlc_callback_init(&owner,&b,callback));
    T(!nlc_callback_schedule(&a,0));T(!nlc_callback_schedule(&b,0));
    callback_mode=4;T(nlc_dispatch(&owner,0,16)==1);T(b.pending);
    callback_mode=1;T(nlc_dispatch(&owner,0,16)==1);
    T(!nlc_callback_remove(&b));T(!nlc_callback_remove(&a));
    T(!nlc_callback_init(&owner,&a,callback));T(!nlc_callback_schedule(&a,0));
    callback_mode=3;T(nlc_dispatch(&owner,0,16)==1);T(owner.stopping && !a.pending);
    T(nlc_callback_schedule(&a,0)==-19);T(!nlc_owner_restart(&owner));
    T(!a.pending && !a.disabled);T(!nlc_callback_remove(&a));
    struct nlc_callback work[NLC_CALLBACKS+1];
    callback_mode=1;
    for(unsigned i=0;i<NLC_CALLBACKS;i++) {
        T(!nlc_callback_init(&owner,&work[i],callback));T(!nlc_callback_schedule(&work[i],0));
    }
    T(nlc_callback_init(&owner,&work[NLC_CALLBACKS],callback)==-28);
    T(nlc_dispatch(&owner,0,3)==3);T(nlc_dispatch(&owner,0,100)==13);
    T(!nlc_dispatch(&owner,0,100));
    for(unsigned i=0;i<NLC_CALLBACKS;i++)T(!nlc_callback_remove(&work[i]));
    owner.callback_serial=UINT32_MAX;T(nlc_callback_init(&owner,&a,callback)==-28);
}
static void skb_tests(void)
{
    fresh();struct nlc_skb *slots[12];
    T(!nlc_skb_alloc(&owner,0));T(!nlc_skb_alloc(&owner,NLC_DATA_BYTES+1));
    for(unsigned i=0;i<12;i++) {slots[i]=nlc_skb_alloc(&owner,1564);T(slots[i]!=0);}
    T(!nlc_skb_alloc(&owner,1));
    T(!nlc_skb_reserve(slots[0],2));
    uint8_t *data=nlc_skb_put(slots[0],64);T(data==arena+2);
    memset(data,0xa5,64);T(!nlc_skb_pull(slots[0],4));T(slots[0]->length==60);
    T(!nlc_rx_submit(&owner,slots[0]));
    uint8_t frame[1514];T(nlc_rx_copy(&owner,frame,59)==-90);T(owner.rx_count==1);
    T(nlc_rx_copy(&owner,frame,sizeof(frame))==60);T(!owner.rx_count);
    for(unsigned i=0;i<60;i++)T(frame[i]==0xa5);
    T(!nlc_rx_copy(&owner,frame,sizeof(frame)));
    for(unsigned i=1;i<12;i++)T(!nlc_skb_free(slots[i]));
    for(unsigned repeat=0;repeat<10000;repeat++) {
        struct nlc_skb *s=nlc_skb_alloc(&owner,1514);T(s!=0);
        T(nlc_skb_put(s,1514)!=0);T(!nlc_rx_submit(&owner,s));
        T(nlc_rx_copy(&owner,frame,sizeof(frame))==1514);
    }
    T(!owner.fault);T(nlc_skb_free(0)==-22);
    fresh();struct nlc_skb *s=nlc_skb_alloc(&owner,1);T(s!=0);
    T(!nlc_skb_reserve(s,2048));T(!nlc_skb_put(s,1));T(owner.fault);
    fresh();s=nlc_skb_alloc(&owner,1);T(s!=0);T(!nlc_skb_free(s));
    T(nlc_skb_free(s)==-5 && owner.fault);
}
static void dma_tests(void)
{
    fresh();struct nlc_skb *s=nlc_skb_alloc(&owner,1564);T(s!=0);
    T(!nlc_skb_reserve(s,2));uint32_t bus=0;
    T(!nlc_dma_map(&owner,s,2,1564,NLC_FROM_DEVICE,&bus));
    T(bus==0x12345002 && s->mappings==1);
    /* A native bus address differs from the process's arena pointer. */
    T((uintptr_t)s->data!=(uintptr_t)bus);
    T(nlc_skb_free(s)==-5);T(s->allocated && s->mappings==1);
    T(!nlc_dma_unmap(&owner,bus,1564,NLC_FROM_DEVICE));T(!nlc_skb_free(s));
    T(nlc_dma_unmap(&owner,bus,1564,NLC_FROM_DEVICE)==-5);
    fresh();s=nlc_skb_alloc(&owner,100);T(s!=0);
    T(nlc_skb_put(s,100)!=0);
    T(!nlc_dma_map(&owner,s,0,100,NLC_TO_DEVICE,&bus));
    T(nlc_dma_unmap(&owner,bus,99,NLC_TO_DEVICE)==-5);T(s->mappings==1);
    T(nlc_dma_unmap(&owner,bus,100,NLC_FROM_DEVICE)==-5);T(s->mappings==1);
    T(!nlc_dma_unmap(&owner,bus,100,NLC_TO_DEVICE));T(!nlc_skb_free(s));
    fresh();s=nlc_skb_alloc(&owner,100);T(s!=0);
    T(nlc_skb_put(s,60)!=0);
    T(nlc_dma_map(&owner,s,0,61,NLC_TO_DEVICE,&bus)==-5);T(!s->mappings);
    fresh();s=nlc_skb_alloc(&owner,100);T(s!=0);
    T(nlc_dma_map(&owner,s,2047,2,NLC_TO_DEVICE,&bus)==-5);T(!s->mappings);
    fresh();s=nlc_skb_alloc(&owner,100);T(s!=0);
    T(nlc_skb_put(s,100)!=0);
    T(!nlc_owner_stop(&owner));T(nlc_dma_map(&owner,s,0,100,NLC_TO_DEVICE,&bus)==-19);
    T(s->allocated);T(!nlc_skb_free(s));
    T(nlc_owner_init(&owner,arena,UINT32_MAX-1,sizeof(arena))==-22);
}
int main(void)
{
    napi_tests();callback_tests();skb_tests();dma_tests();
    printf("netlinux core: %u checks passed\n",checks);return 0;
}
