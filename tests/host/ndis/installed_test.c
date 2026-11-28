/* Production installed-host policy with fake storage and callback transport.
 * No vendor inputs or privileged instructions. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include "ndp_views.h"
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
/* card.package rebuilt as a v9 record with `copies` adapter values (the
 * first named name, the others Value1..), all of one type and data. */
static void with_value(const char *name,uint32_t type,const uint8_t *data,uint32_t bytes,unsigned copies)
{
    struct ndp_build b={0};char n[64];
    for(unsigned i=0;i<copies;i++) {
        if(i) snprintf(n,sizeof(n),"Value%u",i);else snprintf(n,sizeof(n),"%s",name);
        assert(!ndp_build_put(&b,b.count,"adapter/",n,type,data,bytes));
    }
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,card.package,&m));ndp_build_free(&b);
    free(card.package);card.package=m;
}
static void names(void)
{
    strcpy(card.package->name,"Synthetic INF adapter");card.native.nt.ops.write=write_name;
    card.native.ndis.instance_string=0x20000;
    assert(instance_name(&card) && writes==1 && freed==1 && allocations==1);
    assert(card.native.ndis.instance_string==0x10000 && pe_u16(memory)==42 && pe_u16(memory+2)==44 && pe_u32(memory+4)==0x10008);
    for(unsigned i=0;i<21;i++) assert(pe_u16(memory+8+i*2)==(uint8_t)card.package->name[i]);
    assert(!pe_u16(memory+8+42));
    fail_pool=true;assert(!instance_name(&card) && writes==1 && freed==1);fail_pool=false;
    fail_write=true;assert(!instance_name(&card) && writes==2 && freed==2);fail_write=false;
    strcpy(card.package->name,"INF \200\223\350 adapter");
    assert(instance_name(&card) && pe_u16(memory+8+8)==0x20ac && pe_u16(memory+8+10)==0x201c && pe_u16(memory+8+12)==0xe8);
    /* fx-ndis round 14/15: the NT form of a stored value, measured and
     * produced in pieces (ndis_config_measure/ndis_config_piece), on v9
     * records rebuilt with each value (with_value). */
    uint8_t out[600],data[256];uint32_t type,bytes;
    struct ndp_value_view v;
#define VIEW() assert(ndp_value_at(card.package,0,&v))
    strcpy((char *)data,"\200\223\350");with_value("Value\200",NDP_STRING,data,4,1);
    VIEW();assert(parameters(&card) && card.native.ndis.parameters==card.package && ndis_config_measure(&v,&type,&bytes));
    assert(type==2 && bytes==6 && ndis_config_piece(&v,0,out,6) && pe_u16(out)==0x20ac && pe_u16(out+2)==0x201c && pe_u16(out+4)==0xe8);
    assert(ndis_config_piece(&v,2,out,2) && pe_u16(out)==0x201c && !ndis_config_piece(&v,1,out,2) && !ndis_config_piece(&v,4,out,4));
    static const uint8_t multi[]={0xe9,0,0xff,0,0};
    with_value("Value\200",NDP_MULTI_STRING,multi,sizeof(multi),1);
    VIEW();assert(parameters(&card) && ndis_config_measure(&v,&type,&bytes) && type==3 && bytes==10 && ndis_config_piece(&v,0,out,10));
    const uint16_t expected[]={0xe9,0,0xff,0,0};
    assert(!memcmp(out,expected,sizeof(expected)));
    /* Every 256-byte ACP value fits as counted UTF-16. */
    for(unsigned n=127;n<=256;n++) {
        memset(data,'x',n);data[n-1]=data[n-2]=0;with_value("Value\200",NDP_MULTI_STRING,data,n,1);
        VIEW();assert(parameters(&card));
        assert(ndis_config_measure(&v,&type,&bytes) && bytes==n*2 && ndis_config_piece(&v,0,out,bytes) && out[0]=='x' && !out[1]);
    }
    with_value("Value\200",NDP_BINARY,data,0,1);
    VIEW();assert(parameters(&card) && ndis_config_measure(&v,&type,&bytes) && type==4 && !bytes);
    data[0]=0;with_value("Value\200",NDP_EXPAND_STRING,data,1,1);
    VIEW();assert(parameters(&card) && !ndis_config_measure(&v,&type,&bytes));
    with_value("Value\200",NDP_NONE,data,0,1);
    VIEW();assert(parameters(&card) && !ndis_config_measure(&v,&type,&bytes));
    const uint32_t metadata[]={NDP_DWORD_BIG_ENDIAN,NDP_QWORD,8,9,10,0x38,65535};
    memset(data,0,sizeof(data));
    for(unsigned i=0;i<sizeof(metadata)/sizeof(metadata[0]);i++) {
        with_value("Value\200",metadata[i],data,metadata[i]==NDP_DWORD_BIG_ENDIAN?4:metadata[i]==NDP_QWORD?8:0,1);
        VIEW();assert(parameters(&card) && !ndis_config_measure(&v,&type,&bytes));
    }
#undef VIEW
    /* Bind all declared values without a duplicate 32-value runtime cache
     * (v9: no fixed count). */
    with_value("Value\200",NDP_BINARY,data,0,600);
    assert(card.package->parameter_count==600 && parameters(&card) && card.native.ndis.parameters==card.package);
    card.package->parameter_count++;assert(!parameters(&card));card.package->parameter_count--;
    /* v8: a 4,096-character string and a 40,000-character one (longer than
     * a UNICODE_STRING: no NDIS form, the adapter still starts). */
    {
        struct ndp_build b={0};char *text=malloc(40001);assert(text);
        memset(text,'w',40000);text[40000]=0;text[4095]=0;
        assert(!ndp_build_put(&b,0,"adapter/","Help",NDP_STRING,(const uint8_t *)text,4096));
        text[4095]='w';assert(!ndp_build_put(&b,1,"adapter/","Huge",NDP_STRING,(const uint8_t *)text,40001));
        struct ndp_manifest *v8=NULL,*saved=card.package;assert(!ndp_build_finish(&b,card.package,&v8));ndp_build_free(&b);
        card.package=v8;assert(parameters(&card) && card.native.ndis.parameters==v8);
        assert(ndp_value_at(v8,0,&v) && ndis_config_measure(&v,&type,&bytes) && type==2 && bytes==8190);
        for(uint32_t at=0;at<bytes;at+=512) { uint32_t n=bytes-at<512?bytes-at:512;assert(ndis_config_piece(&v,at,out,n) && out[0]=='w' && !out[1]); }
        assert(ndp_value_at(v8,1,&v) && !ndis_config_measure(&v,&type,&bytes));
        card.package=saved;card.native.ndis.parameters=saved;free(v8);free(text);
    }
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
    strcpy(card.package->service,"synthetic");strcpy(card.reason,"previous_attempt_or_store_unavailable");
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
    /* fx-ndis round 14/15: the host's package is a v9 record of its own
     * length (with_value rebuilds it). */
    card.package=calloc(1,sizeof(*card.package));assert(card.package);
    card.package->version=NDP_VERSION;card.package->size=sizeof(*card.package);
    names();persistence();devices();controls();service_stop();free(card.package);
    puts("PASS installed NDIS: INF friendly name, durable fault retry, skipped Device Manager state, update ownership, completed Disable/Enable and timeout, "
         "service stop (netif, halt, initializing, busy, halt timeout, unproved idle)");
}
