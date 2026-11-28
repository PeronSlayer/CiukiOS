/* Production installed-host policy with fake storage and callback transport.
 * No vendor inputs or privileged instructions. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/native.h"
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
#include "src/kernel/ndis/installed.c"

struct task *g_current;
static struct installed card;
static uint64_t clock_us;
static unsigned writes,freed,allocations,notifications,markers,polls;
static bool fail_marker,fail_pool,fail_write,pending_oid,fail_oid;
static uint32_t filter;
static uint8_t memory[512];
int ksnprintf(char *out,size_t capacity,const char *format,...)
{ va_list args;va_start(args,format);int n=vsnprintf(out,capacity,format,args);va_end(args);return n; }
bool ndis_host_live(const struct ndis_user_host *h) { return h && h->state==NDIS_HOST_LIVE; }
uint64_t ndis_execution_now(void) { return clock_us; }
void task_sleep_ms(uint32_t ms) { clock_us+=(uint64_t)ms*1000; }
void net_state_changed(void) { notifications++; }
int kattempt_begin(const struct kattempt_key *k,uint32_t context)
{ assert(k==&card.attempt && context==KATTEMPT_CTX_DRIVERS_INIT);markers++;return fail_marker?-EIO:0; }
uint32_t ndis_nt_pool(struct ndis_nt_runtime *r,uint32_t type,uint32_t bytes,uint32_t tag)
{ assert(r==&card.native.nt && !type && bytes<=sizeof(memory) && tag);allocations++;return fail_pool?0:0x10000; }
int ndis_nt_free(struct ndis_nt_runtime *r,uint32_t at)
{ assert(r==&card.native.nt && (at==0x10000 || at==0x20000));freed++;return 1; }
static int write_name(void *ctx,uint32_t at,const void *data,uint32_t bytes)
{ assert(ctx==&card.native && at==0x10000 && bytes<=sizeof(memory));writes++;if(fail_write) return 0;memcpy(memory,data,bytes);return 1; }
static bool halt_hangs;
void ndis_native_poll(struct ndis_native *n)
{
    assert(n==&card.native);polls++;
    if(n->miniport.state==NDIS_MP_HALTING && !halt_hangs) n->miniport.state=NDIS_MP_STOPPED;
    if(n->miniport.control.live && !pending_oid) {
        n->miniport.control.live=false;n->miniport.control.status=fail_oid?NDIS_FAILURE:NDIS_SUCCESS;
    }
}
int ndis_mp_oid(struct ndis_miniport *m,bool set,uint32_t oid,const void *data,uint32_t bytes)
{
    assert(m==&card.native.miniport && set && oid==0x1010e && bytes==4);
    assert(m->admin_transition && card.control_busy);
    memcpy(&filter,data,4);m->control.live=true;return 1;
}
/* fx-ndis round 12 (lead decision 1): the mediated SERVICE_CONTROL_STOP. */
static unsigned halts,host_stops,netif_stops,faults,clears;static int netif_pending;static bool unproved;
int netif_stop(struct netif *d)
{
    assert(d==card.native.netif);netif_stops++;
    if(netif_pending) { netif_pending--;return -EAGAIN; }
    card.native.host.state=NDIS_HOST_QUARANTINED;card.native.host.idle_proved=!unproved;return unproved?-5:0;
}
int ndis_mp_halt(struct ndis_miniport *m) { assert(m==&card.native.miniport && m->state==NDIS_MP_RUNNING);halts++;m->state=NDIS_MP_HALTING;return 1; }
void ndis_host_stop(struct ndis_user_host *h,const char *why,uint32_t vector,uint32_t eip,uint64_t now)
{ (void)why;(void)vector;(void)eip;(void)now;assert(h==&card.native.host);host_stops++;h->state=NDIS_HOST_QUARANTINED;h->idle_proved=!unproved; }
void ndis_activation_fault(struct ndis_activation *a,const char *why) { (void)why;assert(a==&card.activation);faults++;a->state=NDIS_ACT_FAILED; }
int kattempt_clear(const struct kattempt_key *k,bool defer) { assert(k==&card.attempt && !defer);clears++;return 0; }
static void service_stop(void)
{
    installed[0]=&card;card.pci=(struct pci_func){.dev=3};card.control_busy=false;
    struct pci_func other={.dev=4};assert(ndis_installed_service_stop(&other)==1); /* no NDIS host: not active */
    /* A published interface leaves the stack through netif_stop (halt, fence). */
    struct netif netif={0};card.native.netif=&netif;card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_READY;
    card.activation.attempt=false;netif_pending=2;clock_us=0;
    assert(!ndis_installed_service_stop(&card.pci) && netif_stops==3 && card.activation.state==NDIS_ACT_SKIPPED);
    assert(!strcmp(card.reason,"service_stopped") && !card.control_busy && !faults && !clears && netif.reason==card.reason);
    assert(ndis_installed_service_stop(&card.pci)==1); /* already stopped: not active */
    /* Not published: MiniportHalt here, then the host stop; an open probe attempt closes. */
    card.native.netif=NULL;card.native.host.state=NDIS_HOST_LIVE;card.native.host.idle_proved=false;
    card.activation.state=NDIS_ACT_TESTING;card.activation.attempt=true;card.native.miniport.state=NDIS_MP_RUNNING;
    assert(!ndis_installed_service_stop(&card.pci) && halts==1 && host_stops==1 && clears==1 && !card.activation.attempt);
    assert(card.activation.state==NDIS_ACT_SKIPPED && card.native.miniport.state==NDIS_MP_STOPPED);
    /* Initializing: no halt (NDIS halts only initialized adapters), host stopped. */
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_STARTING;card.activation.attempt=false;
    assert(!ndis_installed_service_stop(&card.pci) && halts==1 && host_stops==2);
    /* A busy control request refuses; a halt that never completes is a contained fault. */
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_DISABLED;card.control_busy=true;
    assert(ndis_installed_service_stop(&card.pci)==-EBUSY);card.control_busy=false;
    card.native.miniport.state=NDIS_MP_RUNNING;halt_hangs=true;clock_us=0;
    assert(ndis_installed_service_stop(&card.pci)==-ETIMEDOUT && faults==1 && card.activation.state==NDIS_ACT_FAILED);
    assert(clock_us>=2000000 && !card.control_busy);halt_hangs=false;
    /* A stop without an idle proof is a fault too. */
    card.native.netif=&netif;card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_READY;unproved=true;
    assert(ndis_installed_service_stop(&card.pci)==-5 && faults==2);unproved=false;card.native.netif=NULL;
}
static void names(void)
{
    strcpy(card.package.name,"Synthetic INF adapter");card.native.nt.ops.write=write_name;
    card.native.ndis.instance_string=0x20000;
    assert(instance_name(&card) && writes==1 && freed==1 && allocations==1);
    assert(card.native.ndis.instance_string==0x10000 && pe_u16(memory)==42 && pe_u16(memory+2)==44 && pe_u32(memory+4)==0x10008);
    for(unsigned i=0;i<21;i++) assert(pe_u16(memory+8+i*2)==(uint8_t)card.package.name[i]);
    assert(!pe_u16(memory+8+42));
    fail_pool=true;assert(!instance_name(&card) && writes==1 && freed==1);fail_pool=false;
    fail_write=true;assert(!instance_name(&card) && writes==2 && freed==2);fail_write=false;
    strcpy(card.package.name,"INF \200\223\350 adapter");
    assert(instance_name(&card) && pe_u16(memory+8+8)==0x20ac && pe_u16(memory+8+10)==0x201c && pe_u16(memory+8+12)==0xe8);
    card.package.parameter_count=1;struct ndis_config_value value;
    struct ndp_parameter *p=&card.package.parameters[0];
    strcpy(p->key,"adapter/");strcpy(p->name,"Value\200");strcpy((char *)p->data,"\200\223\350");p->type=NDP_STRING;p->bytes=4;
    assert(parameters(&card) && card.native.ndis.parameters==&card.package && ndis_config_convert(p,&value));
    assert(value.bytes==6 && pe_u16(value.data)==0x20ac && pe_u16(value.data+2)==0x201c && pe_u16(value.data+4)==0xe8);
    static const uint8_t multi[]={0xe9,0,0xff,0,0};
    p->type=NDP_MULTI_STRING;p->bytes=sizeof(multi);memcpy(p->data,multi,sizeof(multi));
    assert(parameters(&card) && ndis_config_convert(p,&value) && value.type==3 && value.bytes==10);
    const uint16_t expected[]={0xe9,0,0xff,0,0};
    assert(!memcmp(value.data,expected,sizeof(expected)));
    /* Every accepted 256-byte ACP value fits as counted UTF-16. */
    for(unsigned bytes=127;bytes<=256;bytes++) {
        memset(p->data,'x',bytes);p->bytes=bytes;p->data[bytes-1]=p->data[bytes-2]=0;
        assert(parameters(&card));
        assert(ndis_config_convert(p,&value) && value.bytes==bytes*2);
    }
    p->type=NDP_BINARY;p->bytes=0;
    assert(parameters(&card) && ndis_config_convert(p,&value) && value.type==4 && !value.bytes);
    p->type=NDP_EXPAND_STRING;p->bytes=1;p->data[0]=0;
    assert(parameters(&card) && !ndis_config_convert(p,&value));
    p->type=NDP_NONE;p->bytes=0;
    assert(parameters(&card) && !ndis_config_convert(p,&value));
    const uint32_t metadata[]={NDP_DWORD_BIG_ENDIAN,NDP_QWORD,8,9,10,0x38,65535};
    for(unsigned i=0;i<sizeof(metadata)/sizeof(metadata[0]);i++) {
        p->type=metadata[i];p->bytes=p->type==NDP_DWORD_BIG_ENDIAN?4:p->type==NDP_QWORD?8:0;
        assert(parameters(&card) && !ndis_config_convert(p,&value));
    }
    /* Bind all declared values without a duplicate 32-value runtime cache. */
    p->type=NDP_BINARY;p->bytes=0;card.package.parameter_count=NDP_PARAMS;
    for(unsigned i=1;i<NDP_PARAMS;i++) {
        *ndp_parameter_mut(&card.package,i)=*p;snprintf(ndp_parameter_mut(&card.package,i)->name,64,"Value%u",i);
    }
    assert(parameters(&card) && card.native.ndis.parameters==&card.package);
    card.package.parameter_count=NDP_PARAMS+1;assert(!parameters(&card));card.package.parameter_count=1;
}
static void persistence(void)
{
    card.activation.state=NDIS_ACT_FAILED;fail_marker=true;
    persist_fault(&card,0);assert(markers==1 && !card.fault_marked);
    persist_fault(&card,999999);assert(markers==1);
    fail_marker=false;persist_fault(&card,1000000);assert(markers==2 && card.fault_marked);
    persist_fault(&card,3000000);assert(markers==2);
    card.fault_marked=false;card.activation.attempt=true;
    persist_fault(&card,4000000);assert(markers==2);card.activation.attempt=false;
}
static void devices(void)
{
    installed[0]=&card;card.pci=(struct pci_func){.dev=3};
    strcpy(card.package.service,"synthetic");strcpy(card.reason,"previous_attempt_or_store_unavailable");
    struct ciuki_device_record d={0};card.activation.state=NDIS_ACT_SKIPPED;
    ndis_installed_device(&card.pci,&d);
    assert(d.state==CIUKI_DEVICE_QUARANTINED && !strcmp(d.name,"INF \342\202\254\342\200\234\303\250 adapter") && !strcmp(d.driver,"synthetic"));
    assert(!strcmp(ndis_installed_name(&card.pci),d.name) && !strcmp(d.driver_display_name,d.name));
    card.activation.state=NDIS_ACT_FAILED;ndis_installed_device(&card.pci,&d);assert(d.state==CIUKI_DEVICE_QUARANTINED);
    card.activation.state=NDIS_ACT_READY;ndis_installed_device(&card.pci,&d);assert(d.state==CIUKI_DEVICE_READY);
    assert(!ndis_installed_replaceable(&card.pci));
    card.activation.state=NDIS_ACT_DISABLED;card.native.host.state=NDIS_HOST_LIVE;
    assert(ndis_installed_replaceable(&card.pci));
    card.native.miniport.tx[0].live=true;assert(!ndis_installed_replaceable(&card.pci));card.native.miniport.tx[0].live=false;
    card.native.host.irq_pending=true;assert(!ndis_installed_replaceable(&card.pci));card.native.host.irq_pending=false;
    card.native.host.depth=1;assert(!ndis_installed_replaceable(&card.pci));card.native.host.depth=0;
}
static void controls(void)
{
    struct netif netif={0};card.native.netif=&netif;
    assert(admin(&card,false) && filter==0 && card.native.miniport.admin_disabled && !netif.running && netif.administratively_down);
    assert(admin(&card,true) && filter==9 && !card.native.miniport.admin_disabled && netif.running && !netif.stopping);
    assert(notifications==2 && polls>=4);
    clock_us=0;pending_oid=true;assert(!admin(&card,false));assert(clock_us==2000000 && !card.control_busy);
    assert(!card.native.miniport.admin_transition);pending_oid=false;
    card.native.miniport.control.live=false;fail_oid=true;assert(!admin(&card,true));
    card.native.netif=NULL;
}
int main(void)
{
    names();persistence();devices();controls();service_stop();
    puts("PASS installed NDIS: INF friendly name, durable fault retry, skipped Device Manager state, update ownership, completed Disable/Enable and timeout, "
         "service stop (netif, halt, initializing, busy, halt timeout, unproved idle)");
}
