/* Production installed-host policy with fake storage and callback transport.
 * No vendor inputs or privileged instructions. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include "ndp_views.h"
#include "apps/control/driver_pack.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/native.h"
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
/* fx-ndis round 27: cpu.h is excluded; the children query's interrupt bracket. */
static unsigned irq_brackets;
static inline uint32_t irq_save(void) { irq_brackets++;return 0; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
#include <ciuki/kpages.h>
static void *r15_pages_alloc(size_t,enum mm_owner);
static void r15_pages_free(void *,size_t,enum mm_owner);
#undef kpages_alloc_owner
#undef kpages_free_owner
#define kpages_alloc_owner r15_pages_alloc
#define kpages_free_owner r15_pages_free
#include "src/kernel/ndis/installed.c"
static unsigned r15_schedules;
static void r15_schedule(void) { r15_schedules++; }
#define ndis_installed_schedule r15_schedule
#include "src/kernel/ndis/pccard.c"
#undef ndis_installed_schedule
#include "src/kernel/ndis/pccard_native.c"

struct task *g_current;
static struct installed card;
static uint64_t clock_us;
static unsigned writes,freed,allocations,notifications,markers,polls;
static bool fail_marker,fail_pool,fail_write,pending_oid,fail_oid;
static uint32_t filter;
static uint8_t memory[512];
static bool pci_clean_retirement;
static bool r15_active;
static unsigned r15_starts;
int ndis_native_config_forget(struct ndis_native *n) { assert(n->host.state==NDIS_HOST_STOPPED);return 1; }
int ksnprintf(char *out,size_t capacity,const char *format,...)
{ va_list args;va_start(args,format);int n=vsnprintf(out,capacity,format,args);va_end(args);return n; }
bool ndis_host_live(const struct ndis_user_host *h) { return h && h->state==NDIS_HOST_LIVE; }
int ndis_mp_medium(struct ndis_miniport *m,uint32_t medium)
{ assert(m==&card.native.miniport && medium==NDIS_MEDIUM_IRDA);m->medium=medium;return 1; }
int ndis_native_stop(struct ndis_native *n,const char *why)
{ ndis_host_stop(&n->host,why,0,0,ndis_execution_now());if((n->nonpci || pci_clean_retirement) && n->host.idle_proved) n->host.state=NDIS_HOST_STOPPED;if(r15_active && n->pccard && n->host.idle_proved) {
    assert(!ndis_pccard_cleanup(n->pccard));memset(&n->pccard->backend,0,sizeof(n->pccard->backend));n->memory.vxd_provider=NULL;
}return n->host.idle_proved?0:-EIO; }
int ndis_native_fullmac_halt(struct ndis_native *n) { return ndis_mp_halt(&n->miniport); }
int ndis_native_fullmac_oid(struct ndis_native *n,bool set,uint32_t oid,const void *data,uint32_t bytes)
{ return ndis_mp_oid(&n->miniport,set,oid,data,bytes); }
int ndis_native_fullmac_admin(struct ndis_native *n,bool enabled) { (void)n;(void)enabled;return 1; }
uint64_t ndis_execution_now(void) { return clock_us; }
/* fx-ndis round 33 (agent A): the worker's turn while a transaction's thread sleeps (r33a_release.inc). */
static void (*test_sleep_hook)(void);
void task_sleep_ms(uint32_t ms) { clock_us+=(uint64_t)ms*1000;if(test_sleep_hook) test_sleep_hook(); }
void net_state_changed(void) { notifications++; }
static bool netif_retire_busy;
bool netif_retire_external(struct netif *d,void *context,gen_t generation)
{
    assert(context==&card.native && d==card.native.netif && generation==card.native.host.retired_generation);
    if(netif_retire_busy) return false;
    d->vacant=true;d->driver_context=NULL;return true;
}
/* fx-ndis round 32 (teams): the attempt store across a simulated reboot,
 * one open marker per key (the group's members included). */
static struct installed card2,card3;static bool r32_open[3];
static int r32_key(const struct kattempt_key *k)
{ return k==&card.attempt?0:k==&card2.attempt?1:k==&card3.attempt?2:-1; }
int kattempt_begin(const struct kattempt_key *k,uint32_t context)
{ assert(r32_key(k)>=0 && context==KATTEMPT_CTX_DRIVERS_INIT);markers++;if(fail_marker) return -EIO;r32_open[r32_key(k)]=true;return 0; }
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
/* fx-ndis round 25: the orderly unload after the halt (native_ndis.c); here
 * it answers -EAGAIN unload_pending times, then unload_result. */
static unsigned unloads,unload_pending;static int unload_result;
int ndis_native_unload(struct ndis_native *n,uint64_t now)
{
    /* Round 27: a bus running alone unloads with its miniport never started. */
    (void)now;assert(n==&card.native && ndis_host_live(&n->host) &&
                     (n->miniport.state==NDIS_MP_STOPPED || (card.bus_only && n->miniport.state==NDIS_MP_NEW)));unloads++;
    if(unload_pending) { unload_pending--;return -EAGAIN; }
    if(unload_result) { n->host.state=NDIS_HOST_QUARANTINED;return unload_result; }   /* a hang stops the host */
    return 0;
}
void ndis_activation_fault(struct ndis_activation *a,const char *why) { (void)why;assert(a==&card.activation);faults++;a->state=NDIS_ACT_FAILED; }
int kattempt_clear(const struct kattempt_key *k,bool defer) { assert(r32_key(k)>=0 && !defer);clears++;r32_open[r32_key(k)]=false;return 0; }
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
    unload_pending=3;
    assert(!ndis_installed_service_stop(&card.pci) && halts==1 && host_stops==1 && clears==1 && !card.activation.attempt);
    assert(card.activation.state==NDIS_ACT_SKIPPED && card.native.miniport.state==NDIS_MP_STOPPED);
    assert(unloads==4 && !unload_pending);   /* round 25: the unload ran to its end before the host stop */
    /* Initializing: no halt (NDIS halts only initialized adapters), host stopped. */
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_STARTING;card.activation.attempt=false;
    assert(!ndis_installed_service_stop(&card.pci) && halts==1 && host_stops==2);
    /* A busy control request refuses; a halt that never completes is a contained fault. */
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_DISABLED;card.control_busy=true;
    assert(ndis_installed_service_stop(&card.pci)==-EBUSY);card.control_busy=false;
    card.native.miniport.state=NDIS_MP_RUNNING;halt_hangs=true;clock_us=0;
    assert(ndis_installed_service_stop(&card.pci)==-ETIMEDOUT && faults==1 && card.activation.state==NDIS_ACT_FAILED);
    assert(clock_us>=2000000 && !card.control_busy);halt_hangs=false;
    /* Round 25: unload routines past the halt deadline keep the stop going
     * (each carries its own bound); a hung one is a contained fault. */
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_DISABLED;card.native.miniport.state=NDIS_MP_RUNNING;
    clock_us=0;unload_pending=2500;unloads=0;unsigned stops=host_stops;
    assert(!ndis_installed_service_stop(&card.pci) && unloads==2501 && clock_us>=2500000 && host_stops==stops+1);
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_DISABLED;card.native.miniport.state=NDIS_MP_RUNNING;
    unload_result=-EIO;stops=host_stops;
    assert(ndis_installed_service_stop(&card.pci)==-EIO && faults==2 && card.activation.state==NDIS_ACT_FAILED && host_stops==stops);
    unload_result=0;
    /* A stop without an idle proof is a fault too. */
    card.native.netif=&netif;card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_READY;unproved=true;
    assert(ndis_installed_service_stop(&card.pci)==-5 && faults==3);unproved=false;card.native.netif=NULL;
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
/* fx-ndis round 24: DllInitialize of the export drivers before DriverEntry
 * (MmCallDllInitialize): dependencies first, RegistryPath the service key of
 * the base name, a failure status or no answer fails the start. */
static struct ndis_native_module modules_r24[2];static unsigned logs;
void klog(const char *format,...) { (void)format;logs++; }
static uint32_t dll_routines[8],dll_paths[8],dll_status[2];static unsigned dll_calls,dll_answer_after;
static uint8_t path_text[256];
static const struct ntimage *r32_dll_image;   /* round 32: an export driver loaded into a running host */
uint32_t ntimage_dll_initialize(const struct ntimage *d)
{ return d==&modules_r24[0].image?0x401000u:d==&modules_r24[1].image?0x501000u:r32_dll_image && d==r32_dll_image?0x601000u:0; }
int ndis_native_enqueue(struct ndis_native *n,enum ndis_host_kind kind,uint32_t address,unsigned argc,const uint32_t *args,uint64_t now,uint32_t *token)
{
    (void)now;assert(n==&card.native && kind==NDIS_HOST_LIFECYCLE && (argc==1 || argc==2));   /* round 30: a protocol's DriverEntry takes two */
    dll_routines[dll_calls]=address;dll_paths[dll_calls]=args[argc-1];*token=++dll_calls;return 1;
}
int ndis_native_take_result(struct ndis_native *n,uint32_t generation,uint32_t token,uint32_t *result)
{ (void)generation;assert(n==&card.native);if(polls<dll_answer_after) return 0;*result=dll_status[token-1];return 1; }
static int write_path(void *ctx,uint32_t at,const void *data,uint32_t bytes)
{ assert(ctx==&card.native && at>=0x10000 && at-0x10000+bytes<=sizeof(path_text));memcpy(path_text+(at-0x10000),data,bytes);return 1; }
static void dll_initialize(void)
{
    card.native.host.state=NDIS_HOST_LIVE;card.native.nt.ops.write=write_path;
    strcpy(modules_r24[0].name,"NVSNPU.SYS");strcpy(modules_r24[1].name,"NVNRM.SYS");
    card.native.modules[0]=&modules_r24[0];card.native.modules[1]=&modules_r24[1];card.native.module_count=2;
    dll_calls=0;dll_status[0]=dll_status[1]=0;polls=0;dll_answer_after=3;unsigned before=freed;
    assert(modules_initialize(&card) && dll_calls==2 && dll_routines[0]==0x401000 && dll_routines[1]==0x501000 && freed==before+2);
    /* The last RegistryPath: a counted UTF-16 string after its UNICODE_STRING. */
    static const char want[]="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\NVNRM";
    assert(dll_paths[1]==0x10000 && path_text[0]==(sizeof(want)-1)*2 && path_text[2]==sizeof(want)*2);
    for(unsigned i=0;i<sizeof(want);i++) assert(path_text[8+2*i]==(uint8_t)want[i] && !path_text[9+2*i]);
    /* A failure status stops the host and fails the start. */
    dll_calls=0;dll_status[1]=0xc0000001u;unsigned stops=host_stops;
    assert(!modules_initialize(&card) && dll_calls==2 && host_stops==stops+1 && card.native.host.state!=NDIS_HOST_LIVE && logs);
    /* No answer within 2 s: a hang. */
    card.native.host.state=NDIS_HOST_LIVE;dll_calls=0;dll_status[1]=0;dll_answer_after=UINT32_MAX;stops=host_stops;
    uint64_t started=clock_us;
    assert(!modules_initialize(&card) && dll_calls==1 && host_stops==stops+1 && clock_us-started>=2000000);
    card.native.module_count=0;card.native.modules[0]=card.native.modules[1]=0;card.native.nt.ops.write=0;
    card.native.host.state=NDIS_HOST_NEW;
    puts("PASS round 24 export drivers: DllInitialize in dependency order with the service RegistryPath, failure and hang stop the host");
}
/* fx-ndis round 26 (lead decision 3): the installed packages of a function by kind, and the bus package's
 * sequence before the child's miniport (bus.c is the model's; here its result is scripted). */
static struct ndp_manifest *r26_found[3];static unsigned r26_finds[3];
static struct ndp_manifest *r26_package(uint32_t kind,const char *id)
{
    struct ndp_manifest *m=calloc(1,sizeof(*m));assert(m);m->version=NDP_VERSION;m->size=sizeof(*m);m->tail.kind=kind;
    snprintf(m->hardware_id,sizeof(m->hardware_id),"%s",id);snprintf(m->service,sizeof(m->service),kind==NDP_KIND_BUS?"nvnetbus":"NVENETFD");
    return m;
}
int ndis_package_find_kind(const struct pci_func *p,uint32_t kind,struct ndp_manifest **out,char path[240])
{
    assert(p && kind<=NDP_KIND_CHILD && out && path);r26_finds[kind]++;
    if(!r26_found[kind]) return 0;
    *out=r26_package(kind,r26_found[kind]->hardware_id);snprintf(path,240,"/System/drivers/k%u/x.sys",(unsigned)kind);
    memcpy((*out)->driver_version,r26_found[kind]->driver_version,sizeof((*out)->driver_version));(*out)->device=r26_found[kind]->device;   /* round 33 */
    return 1;
}
int ndis_package_find(const struct pci_func *p,struct ndp_manifest **out,char path[240]) { return ndis_package_find_kind(p,NDP_KIND_MINIPORT,out,path); }
void ndis_package_release(struct ndp_manifest *m) { free(m); }
/* fx-ndis round 32: bus packages installed on devnodes below the function, scripted by their devnode IDs. */
static const char *r32_child_bus_ids[3];static unsigned r32_child_bus_lookups;
/* fx-ndis round 33 (agent B): a whole package record to return instead (r33b_installed.inc). */
static const struct ndp_manifest *r33b_child_bus[2];
unsigned ndis_package_child_buses(const struct pci_func *p,struct ndis_child_bus_package *out,unsigned cap)
{
    assert(p && out && cap==NDIS_BUS_CHILD_PACKAGES);r32_child_bus_lookups++;unsigned n=0;
    for(;n<2 && r32_child_bus_ids[n];n++) {
        if(r33b_child_bus[n]) { out[n].package=malloc(sizeof(*out[n].package));assert(out[n].package);memcpy(out[n].package,r33b_child_bus[n],sizeof(*out[n].package)); }
        else out[n].package=r26_package(NDP_KIND_BUS,r32_child_bus_ids[n]);
        snprintf(out[n].path,240,"/System/drivers/cb%u/c.sys",n);
    }
    return n;
}
/* fx-ndis round 30 (stage (b)): the protocol that binds the adapter's package, scripted; round 31: up to
 * r30_protocols of them (the second: another driver, without a virtual package). */
static bool r30_protocol,r30_virtual;static unsigned r30_lookups,r30_protocols=1;
static uint8_t r32_seal;static uint32_t r32_bytes;
unsigned ndis_package_protocols_for(const struct ndp_manifest *adapter,struct ndis_protocol_package *out,unsigned cap)
{
    assert(adapter && out && cap==NDIS_BIND_PROTOCOLS);r30_lookups++;
    if(!r30_protocol) return 0;
    for(unsigned k=0;k<r30_protocols;k++) {
        struct ndp_manifest *m=calloc(1,sizeof(*m));assert(m);m->tail.kind=NDP_KIND_PROTOCOL;m->file_count=1;
        strcpy(m->service,k?"Other":"iANSProtocol");strcpy(m->package,k?"other-proto":"ansp2kxp-iansprotocol");strcpy(m->files[0].name,k?"other.sys":"ianswxp.sys");
        m->seal[0]=(uint8_t)(0xd0+k+r32_seal);m->files[0].bytes=r32_bytes;   /* round 32: a new seal, an image to read */
        out[k].protocol=m;out[k].virtual_package=0;
        if(r30_virtual && !k) { out[k].virtual_package=calloc(1,sizeof(*out[k].virtual_package));assert(out[k].virtual_package);out[k].virtual_package->tail.kind=NDP_KIND_VIRTUAL; }
        snprintf(out[k].path,240,"/System/drivers/%s/%s",m->package,m->files[0].name);
    }
    return r30_protocols;
}
int ndis_module_name(const char *file,char out[NDIS_MODULE_NAME])
{
    size_t n=strlen(file);if(!n || n>=NDIS_MODULE_NAME) return 0;
    for(size_t i=0;i<=n;i++) out[i]=(char)(file[i]>='a' && file[i]<='z'?file[i]-32:file[i]);
    return 1;
}
static int r26_poll[8];static unsigned r26_polls,r26_starts;static uint32_t r26_start_args[2];static const char *r26_id;
/* Round 27: each scripted answer may also move the host to a state (0: unchanged). */
static enum ndis_bus_host_state r27_state[8];
int ndis_bus_host_poll(struct ndis_bus_host *b,uint64_t now,const char *matching_id)
{ (void)now;assert(b==card.bus_host);r26_id=matching_id;if(r27_state[r26_polls]) b->state=r27_state[r26_polls];return r26_poll[r26_polls++]; }
static unsigned r27_attaches,r27_child_starts,r27_inits,r27_failures;static bool r27_refuse;
int ndis_bus_host_attach(struct ndis_bus_host *b)
{ assert(b==card.bus_host && b->state==NDIS_BUS_HOST_ENUMERATED);r27_attaches++;if(r27_refuse) return 0;b->state=NDIS_BUS_HOST_ATTACHED;return 1; }
int ndis_bus_host_child_start(struct ndis_bus_host *b)
{ assert(b==card.bus_host && b->state==NDIS_BUS_HOST_ATTACHED);r27_child_starts++;b->state=NDIS_BUS_HOST_STARTING;return 1; }
int ndis_bus_host_child_failed(struct ndis_bus_host *b,uint32_t problem,const char *why)
{ assert(b==card.bus_host);r27_failures++;b->state=NDIS_BUS_HOST_CHILD_PROBLEM;b->child_problem=problem;b->child_reason=why;return 1; }
int ndis_mp_initialize(struct ndis_miniport *m)
{ assert(m==&card.native.miniport && m->entry_done && m->hold_initialize);r27_inits++;m->state=NDIS_MP_INITIALIZING;return 1; }
int ndis_native_miniport_start(struct ndis_native *n,uint32_t driver,uint32_t path)
{ assert(n==&card.native);if(r15_active) { r15_starts++;n->miniport.state=NDIS_MP_RUNNING;card.activation.state=NDIS_ACT_TESTING; }r26_starts++;r26_start_args[0]=driver;r26_start_args[1]=path;return 1; }
static void round26_bus(void)
{
    struct installed *s=calloc(1,sizeof(*s));assert(s);
    struct pci_func ethernet={.class_code=2,.subclass=0,.dev=5},bridge={.class_code=6,.subclass=0x80,.dev=5};
    static struct ndp_manifest mini,bus,child;
    mini.tail.kind=0;strcpy(mini.hardware_id,"PCI\\VEN_10DE&DEV_0066");
    strcpy(bus.hardware_id,"PCI\\VEN_10DE&DEV_00DF");strcpy(child.hardware_id,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF");
    /* A miniport package on an Ethernet function. */
    r26_found[0]=&mini;r26_found[1]=r26_found[2]=0;
    assert(lookup(s,&ethernet) && s->package && !s->package->tail.kind && !s->bus_package);free(s->package);s->package=0;
    /* A bridge-class function is never a miniport's; a bus package with its child's package is. */
    memset(r26_finds,0,sizeof(r26_finds));r26_found[1]=&bus;r26_found[2]=&child;
    assert(lookup(s,&bridge) && !r26_finds[0] && s->bus_package && s->bus_package->tail.kind==NDP_KIND_BUS &&
           s->package->tail.kind==NDP_KIND_CHILD && !strcmp(s->package->hardware_id,child.hardware_id) && !strncmp(s->bus_path,"/System/drivers/k1/",19));
    /* Both kinds on one function. Round 33 (agent B, decision 3b): Windows'
     * driver selection, not "neither starts": equal rank, no DriverVer (a
     * full tie): the miniport package; the bus package when it is newer;
     * at the same date the higher version; the better rank before any date. */
    unsigned before=logs;struct ndp_manifest *kept_bus=s->bus_package,*kept=s->package;s->package=0;s->bus_package=0;
    r26_found[0]=&mini;
    assert(lookup(s,&ethernet) && s->package && !s->package->tail.kind && !s->bus_package && logs==before+1);free(s->package);s->package=0;
    strcpy(bus.driver_version,"07/01/2003,1.0");strcpy(mini.driver_version,"06/30/2003,9.0");
    assert(lookup(s,&ethernet) && s->bus_package && s->package->tail.kind==NDP_KIND_CHILD && logs==before+2);
    free(s->package);free(s->bus_package);s->package=s->bus_package=0;
    strcpy(mini.driver_version,"07/01/2003,1.1");
    assert(lookup(s,&ethernet) && !s->package->tail.kind && !s->bus_package);free(s->package);s->package=0;
    strcpy(mini.driver_version,"01/01/1999");mini.device=(struct ndp_device){.vendor=0x10de,.device=0x0066};
    assert(lookup(s,&ethernet) && !s->package->tail.kind && !s->bus_package);free(s->package);s->package=0;   /* rank 21 against 0 */
    mini.device=(struct ndp_device){0};mini.driver_version[0]=bus.driver_version[0]=0;s->bus_package=kept_bus;before=logs-1u;
    /* Round 27: a bus package without its child's package runs alone (the bus package is the host's package). */
    r26_found[0]=0;r26_found[2]=0;assert(s->bus_package==kept_bus);s->bus_package=0;   /* kept_bus stays the test's */
    assert(lookup(s,&bridge) && s->bus_only && !s->bus_package && s->package && s->package->tail.kind==NDP_KIND_BUS &&
           logs==before+2 && !strncmp(s->path,"/System/drivers/k1/",19));
    free(s->package);s->package=0;s->bus_only=false;
    /* Round 27 (lead decision 4), in initialized(): enumeration (-EAGAIN waits), then the child's miniport
     * DriverEntry with MiniportInitialize held, then AddDevice and the child's START, then MiniportInitialize. */
    card.bus_package=kept_bus;card.package=kept;struct ndis_bus_host host;memset(&host,0,sizeof(host));card.bus_host=&host;
    card.bus_ready=false;card.mp_driver=0x20d000;card.mp_path=0x20e000;card.native.host.state=NDIS_HOST_LIVE;
    struct ndis_miniport *m=&card.native.miniport;
    m->state=NDIS_MP_NEW;m->hold_initialize=m->entry_done=m->entry_failed=m->init_failed=false;
    memset(r27_state,0,sizeof(r27_state));r26_polls=0;r26_poll[0]=-EAGAIN;
    r26_poll[1]=0;r27_state[1]=NDIS_BUS_HOST_ENUMERATED;host.child=0;
    r26_poll[2]=0;r26_poll[3]=0;r26_poll[4]=-EAGAIN;r26_poll[5]=0;r27_state[5]=NDIS_BUS_HOST_READY;
    assert(initialized(&card)==0 && !r26_starts && !strcmp(r26_id,child.hardware_id));
    assert(initialized(&card)==0 && r26_starts==1 && m->hold_initialize && r26_start_args[0]==0x20d000 && r26_start_args[1]==0x20e000 &&
           !r27_attaches && !strcmp(card.reason,"starting_child_driver"));
    m->state=NDIS_MP_ENTRY;assert(initialized(&card)==0 && !r27_attaches);           /* DriverEntry still running */
    m->state=NDIS_MP_REGISTERED;m->entry_done=true;
    assert(initialized(&card)==0 && r27_attaches==1 && r27_child_starts==1 && !r27_inits && !strcmp(card.reason,"starting_child_device"));
    assert(initialized(&card)==0 && !card.bus_ready);                                 /* START and the post-start pass */
    assert(initialized(&card)==0 && card.bus_ready && r27_inits==1 && !strcmp(card.reason,"initializing"));
    m->state=NDIS_MP_RUNNING;assert(initialized(&card)==1);
    /* MiniportInitialize failing below the bus: the child's problem (code 10), the bus running (2). */
    m->state=NDIS_MP_STOPPED;m->init_failed=true;
    assert(initialized(&card)==2 && r27_failures==1 && host.child_problem==10 &&
           !strcmp(card.reason,"bus_running_child_problem_10:initialize-failed"));
    /* DriverEntry failing below the bus: code 37, the bus running. */
    card.bus_ready=false;m->init_failed=false;m->entry_done=false;m->entry_failed=true;m->state=NDIS_MP_STOPPED;
    r26_polls=0;r26_poll[0]=0;r27_state[0]=NDIS_BUS_HOST_ENUMERATED;
    assert(initialized(&card)==2 && r27_failures==2 && host.child_problem==37 && !strcmp(card.reason,"bus_running_child_problem_37:driver-entry-failed"));
    /* A child problem the bus host reports (a conflict, a failed START, a post-start state): 2, no fault. */
    m->entry_failed=false;m->state=NDIS_MP_REGISTERED;r26_polls=0;r26_poll[0]=-ENODEV;r27_state[0]=NDIS_BUS_HOST_CHILD_PROBLEM;
    host.child_problem=12;host.child_reason="resource-conflict";card.activation.attempt=true;unsigned cleared=clears;
    assert(initialized(&card)==2 && clears==cleared && card.activation.attempt && !strcmp(card.reason,"bus_running_child_problem_12:resource-conflict"));
    /* No child matches the package: 2 (the miniport is never started). */
    unsigned starts=r26_starts;m->state=NDIS_MP_NEW;r26_polls=0;r26_poll[0]=0;r27_state[0]=NDIS_BUS_HOST_ENUMERATED;
    host.child=NDIS_BUS_NO_CHILD;host.child_problem=28;host.child_reason="no-matching-child";
    assert(initialized(&card)==2 && r26_starts==starts && !strcmp(card.reason,"bus_running_child_problem_28:no-matching-child"));
    /* AddDevice refused: -1 (a fault). */
    host.child=0;m->state=NDIS_MP_REGISTERED;m->entry_done=true;r26_polls=0;r26_poll[0]=0;r27_state[0]=NDIS_BUS_HOST_ENUMERATED;r27_refuse=true;
    assert(initialized(&card)==-1);r27_refuse=false;
    /* The bus device's own problem closes the attempt (not a hang) and names the problem. */
    card.bus_ready=false;r26_polls=0;r26_poll[0]=-ENODEV;r27_state[0]=NDIS_BUS_HOST_PROBLEM;host.problem=10;host.reason="start-failed";
    card.activation.attempt=true;cleared=clears;
    assert(initialized(&card)==-1 && clears==cleared+1 && !card.activation.attempt && !strcmp(card.reason,"bus_device_problem_10:start-failed"));
    /* A fault: -1 with the attempt kept (the next boot skips it). */
    card.bus_ready=false;r26_polls=0;r26_poll[0]=-EIO;r27_state[0]=0;card.activation.attempt=true;cleared=clears;
    assert(initialized(&card)==-1 && clears==cleared && card.activation.attempt);
    m->state=NDIS_MP_NEW;m->hold_initialize=m->entry_done=false;
    card.bus_package=0;card.bus_host=0;card.activation.attempt=false;card.native.host.state=NDIS_HOST_NEW;free(kept_bus);free(kept);free(s);
    puts("PASS round 26 bus packages: lookup by kind (miniport on Ethernet, bus with its child's package on any class, "
         "contradictory installations, bus without child running alone), round 27 order (enumeration, DriverEntry held, "
         "AddDevice and START, MiniportInitialize), child problems keeping the bus, bus problem vs fault");
}
/* fx-ndis round 27: a bus running alone (NDIS_ACT_BUS) in Device Manager, its children query, Disable. */
static void round27_children(void)
{
    struct ndp_manifest *bus=r26_package(NDP_KIND_BUS,"PCI\\VEN_10DE&DEV_00DF");strcpy(bus->name,"NVIDIA Network Bus Enumerator");
    struct ndis_bus_host *host=calloc(1,sizeof(*host));assert(host);
    struct installed *saved=installed[0];installed[0]=&card;
    struct ndp_manifest *saved_package=card.package;card.package=bus;card.bus_only=true;card.bus_host=host;
    card.pci=(struct pci_func){.bus=0,.dev=5,.fn=0,.class_code=6,.subclass=0x80};
    card.activation.state=NDIS_ACT_BUS;snprintf(card.reason,sizeof(card.reason),"bus_running_child_problem_28:no-driver-installed");
    host->state=NDIS_BUS_HOST_ENUMERATED;host->child=NDIS_BUS_NO_CHILD;host->bus.children=2;
    host->bus.capacity=8;host->bus.child=calloc(host->bus.capacity,sizeof(*host->bus.child));assert(host->bus.child);   /* round 30 */
    struct ndis_bus_child *c=&host->bus.child[0];
    strcpy(c->device_id,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF");strcpy(c->instance_id,"0");
    memcpy(c->hardware_ids,"A\\B\0C\\D\0",9);c->hardware_ok=true;
    c->description[0]='N';c->description[1]='v';c->description[2]=0x00e8;c->description[3]=0xd83d;c->description[4]=0xde00;c->description[5]=0;
    c->location[0]=0xd800;c->location[1]='x';c->location[2]=0;c->device_state=0x22;
    host->bus.child[1].removed=true;
    /* The function is a System device named by the bus INF. */
    struct ciuki_device_record d;memset(&d,0,sizeof(d));d.class_id=CIUKI_DEVICE_NETWORK;
    ndis_installed_device(&card.pci,&d);
    assert(d.class_id==CIUKI_DEVICE_SYSTEM && !strcmp(d.name,"NVIDIA Network Bus Enumerator") && !strcmp(d.driver,"nvnetbus") && d.state==CIUKI_DEVICE_READY);
    /* Its children: no driver installed (code 28), the device text in UTF-8, the PnP flags. */
    static struct ciuki_device_children q;memset(&q,0,sizeof(q));q.bus=0;q.slot=5;q.function=0;
    unsigned brackets=irq_brackets;
    assert(!ndis_installed_children(&q) && irq_brackets==brackets+1);
    assert(q.flags==(CIUKI_DEVICE_CHILDREN_BUS|CIUKI_DEVICE_CHILDREN_RUNNING) && q.count==2 && !strcmp(q.bus_name,"NVIDIA Network Bus Enumerator") &&
           !strcmp(q.bus_service,"nvnetbus") && !q.problem);
    const struct ciuki_bus_child *o=&q.children[0];
    assert(o->problem==28 && !o->started && o->flags==(CIUKI_BUS_CHILD_HIDDEN|CIUKI_BUS_CHILD_NOT_DISABLEABLE) && !o->driver_name[0] &&
           !strcmp(o->device_id,c->device_id) && !memcmp(o->hardware_ids,"A\\B\0C\\D\0\0",10) && !o->compatible_ids[0] &&
           !strcmp(o->description,"Nv\xc3\xa8\xf0\x9f\x98\x80") && !strcmp(o->location,"\xef\xbf\xbdx") && !strcmp(o->reason,"no-driver-installed"));
    assert(q.children[1].flags==CIUKI_BUS_CHILD_REMOVED);
    /* Another function: nothing. */
    memset(&q,0,sizeof(q));q.slot=6;assert(!ndis_installed_children(&q) && !q.flags && !q.count);
    /* Round 30 (lead decision 5): six devnodes, more than version 1's four:
     * version 1 still answers the first four; version 2 pages through all,
     * each with the root as parent and what it reported itself. */
    host->bus.children=6;
    for(unsigned k=2;k<6;k++) { snprintf(host->bus.child[k].device_id,NDIS_BUS_ID_BYTES,"BUS\\CHILD%u",k);host->bus.child[k].grandchildren=k==5?2:0; }
    memset(&q,0,sizeof(q));q.slot=5;assert(!ndis_installed_children(&q) && q.count==4);
    static struct ciuki_device_children_page pg;unsigned seen=0;
    for(uint32_t first=0;;first+=pg.count) {
        memset(&pg,0,sizeof(pg));pg.slot=5;pg.first=first;brackets=irq_brackets;
        assert(!ndis_installed_children_page(&pg) && irq_brackets==brackets+1 && pg.total==6 &&
               pg.flags==(CIUKI_DEVICE_CHILDREN_BUS|CIUKI_DEVICE_CHILDREN_RUNNING) && !strcmp(pg.bus_service,"nvnetbus"));
        assert(pg.count==(first<4?4u:first<6?6u-first:0u));
        for(unsigned n=0;n<pg.count;n++) {
            assert(pg.children[n].index==first+n && pg.parent[n]==CIUKI_BUS_CHILD_ROOT && pg.reported[n]==(first+n==5?2u:0u));
            if(first+n>=2) { char id[32];snprintf(id,sizeof(id),"BUS\\CHILD%u",first+n);assert(!strcmp(pg.children[n].device_id,id)); }
            seen++;
        }
        if(first+pg.count>=pg.total) break;
    }
    assert(seen==6 && !strcmp(pg.children[1].device_id,"BUS\\CHILD5"));
    memset(&pg,0,sizeof(pg));pg.slot=5;pg.first=9;assert(!ndis_installed_children_page(&pg) && pg.total==6 && !pg.count);
    memset(&pg,0,sizeof(pg));pg.slot=6;assert(!ndis_installed_children_page(&pg) && !pg.flags && !pg.total);
    host->bus.children=2;
    /* A child package bound to child 0 with a problem: its INF name and service, the host's problem. */
    struct ndp_manifest *net=r26_package(NDP_KIND_CHILD,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF");strcpy(net->name,"NVIDIA nForce Networking Controller");
    card.bus_only=false;card.bus_package=bus;card.package=net;host->child=0;host->state=NDIS_BUS_HOST_CHILD_PROBLEM;
    host->child_problem=10;host->child_reason="start-failed";
    memset(&q,0,sizeof(q));q.slot=5;assert(!ndis_installed_children(&q) && q.count==2);
    assert(q.children[0].flags&CIUKI_BUS_CHILD_DRIVER && q.children[0].problem==10 && !strcmp(q.children[0].driver_name,"NVIDIA nForce Networking Controller") &&
           !strcmp(q.children[0].service,"NVENETFD") && !strcmp(q.children[0].reason,"start-failed") && q.children[1].problem==28);
    memset(&d,0,sizeof(d));ndis_installed_device(&card.pci,&d);
    assert(d.class_id==CIUKI_DEVICE_SYSTEM && !strcmp(d.name,"NVIDIA Network Bus Enumerator"));
    /* A bus with its own problem: no children, the problem. */
    host->state=NDIS_BUS_HOST_PROBLEM;host->problem=43;memset(&q,0,sizeof(q));q.slot=5;
    assert(!ndis_installed_children(&q) && q.flags==CIUKI_DEVICE_CHILDREN_BUS && !q.count && q.problem==43);
    /* Disable of a bus running alone stops its host in order (bus removal, unload); Enable starts it again. */
    card.bus_package=0;card.package=bus;card.bus_only=true;host->state=NDIS_BUS_HOST_ENUMERATED;
    card.native.host.state=NDIS_HOST_LIVE;card.native.miniport.state=NDIS_MP_NEW;card.control_busy=false;
    unsigned u=unloads,stops=host_stops;unload_pending=1;unload_result=0;
    /* (ndis_installed_control's Disable of NDIS_ACT_BUS is this stop, then reason "disabled".) */
    assert(ndis_installed_service_stop(&card.pci)==0 && unloads==u+2 && host_stops==stops+1 && card.activation.state==NDIS_ACT_SKIPPED &&
           !strcmp(card.reason,"service_stopped"));
    /* An unload that hangs is a fault (the host stopped by it). */
    card.activation.state=NDIS_ACT_BUS;card.native.host.state=NDIS_HOST_LIVE;unload_result=-5;unsigned f=faults;
    assert(ndis_installed_service_stop(&card.pci)==-5 && faults==f+1 && card.activation.state==NDIS_ACT_FAILED);unload_result=0;
    card.activation.state=NDIS_ACT_NEW;card.native.host.state=NDIS_HOST_NEW;
    installed[0]=saved;card.package=saved_package;card.bus_only=false;card.bus_package=0;card.bus_host=0;
    free(host->bus.child);free(host);free(bus);free(net);
    puts("PASS round 27 bus children: the function a System device named by its bus INF, children with code 28 until a "
         "driver is installed, UTF-8 device texts, PnP flags, the bound child package and its problem, a bus problem, "
         "the orderly stop (Disable) of a bus running alone and its unload hang");
}
/* fx-ndis round 32: the devnode tree in Device Manager's children page:
 * the PnP manager's order (a devnode before its children), each devnode's
 * parent, a child bus with its package's name, the network child bound to
 * a grandchild; lookup keeps the bus packages installed below the function. */
#define R32_NET_ID "R32\\NET_0001"
static void round32_children_tree(void)
{
    struct ndp_manifest *bus=r26_package(NDP_KIND_BUS,"PCI\\VEN_10DE&DEV_00DF");strcpy(bus->name,"Model Function Bus");
    struct ndp_manifest *net=r26_package(NDP_KIND_CHILD,"R32\\NET_0001");strcpy(net->name,"Model Network Device");
    struct ndis_bus_host *host=calloc(1,sizeof(*host));assert(host);
    struct installed *saved=installed[0];installed[0]=&card;
    struct ndp_manifest *saved_package=card.package;card.package=net;card.bus_package=bus;card.bus_only=false;card.bus_host=host;
    card.pci=(struct pci_func){.bus=0,.dev=7,.fn=0,.class_code=6,.subclass=0x80};
    card.activation.state=NDIS_ACT_READY;snprintf(card.reason,sizeof(card.reason),"running");
    /* Table order C0, C1, G0, G1 (G0 and G1 below C0); C0 driven by a child bus package. */
    host->state=NDIS_BUS_HOST_READY;host->child=2;host->bus.children=4;host->bus.capacity=4;
    host->bus.child=calloc(4,sizeof(*host->bus.child));assert(host->bus.child);
    host->bus.driver_count=host->bus.driver_capacity=1;host->bus.drivers=calloc(1,sizeof(*host->bus.drivers));assert(host->bus.drivers);
    strcpy(host->bus.drivers[0].name,"Model Child Bus");strcpy(host->bus.drivers[0].service,"cbus");
    static const char *const ids[4]={"R32\\CHILDBUS","R32\\LEAF",R32_NET_ID,"R32\\NODRIVER"};
    for(unsigned k=0;k<4;k++) { strcpy(host->bus.child[k].device_id,ids[k]);host->bus.child[k].parent=k>=2?1u:0u;host->bus.child[k].depth=k>=2?2u:1u; }
    host->bus.child[0].driver=1;host->bus.child[0].added=host->bus.child[0].started=host->bus.child[0].enumerated=true;host->bus.child[0].grandchildren=2;
    host->bus.child[2].started=true;
    static struct ciuki_device_children_page pg;
    memset(&pg,0,sizeof(pg));pg.slot=7;assert(!ndis_installed_children_page(&pg) && pg.total==4 && pg.count==4);
    const unsigned order[4]={0,2,3,1},parent[4]={CIUKI_BUS_CHILD_ROOT,0,0,CIUKI_BUS_CHILD_ROOT},reported[4]={2,0,0,0};
    for(unsigned n=0;n<4;n++) assert(pg.children[n].index==order[n] && pg.parent[n]==parent[n] && pg.reported[n]==reported[n] &&
                                     !strcmp(pg.children[n].device_id,ids[order[n]]));
    const struct ciuki_bus_child *o=&pg.children[0];
    assert(o->flags==(CIUKI_BUS_CHILD_DRIVER|CIUKI_BUS_CHILD_BUS) && !strcmp(o->driver_name,"Model Child Bus") && !strcmp(o->service,"cbus") && !o->problem &&
           !strcmp(o->reason,"running") && o->started);
    o=&pg.children[1];
    assert(o->flags==CIUKI_BUS_CHILD_DRIVER && !strcmp(o->driver_name,"Model Network Device") && !strcmp(o->service,"NVENETFD") && !o->problem);
    assert(pg.children[2].problem==28 && !strcmp(pg.children[2].reason,"no-driver-installed") && pg.children[3].problem==28);
    /* A page from position 2: G1, then C1. */
    memset(&pg,0,sizeof(pg));pg.slot=7;pg.first=2;
    assert(!ndis_installed_children_page(&pg) && pg.count==2 && pg.children[0].index==3 && pg.parent[0]==0 && pg.children[1].index==1);
    /* Version 1: the first four in the same order. */
    static struct ciuki_device_children q;memset(&q,0,sizeof(q));q.slot=7;
    assert(!ndis_installed_children(&q) && q.count==4 && q.children[1].index==2 && q.children[3].index==1);
    /* A child bus whose DriverEntry failed: its problem, its package still named. */
    host->bus.child[0].problem=37;host->bus.child[0].problem_reason="driver-entry-failed";host->bus.child[0].started=false;
    memset(&pg,0,sizeof(pg));pg.slot=7;assert(!ndis_installed_children_page(&pg) && pg.children[0].problem==37 &&
                                                 !strcmp(pg.children[0].reason,"driver-entry-failed") && pg.children[0].flags==(CIUKI_BUS_CHILD_DRIVER|CIUKI_BUS_CHILD_BUS));
    /* lookup: a bus package with its child's package keeps the bus packages installed below the function. */
    installed[0]=saved;card.package=saved_package;card.bus_only=false;card.bus_package=0;card.bus_host=0;card.activation.state=NDIS_ACT_NEW;
    free(host->bus.child);free(host->bus.drivers);free(host);free(bus);free(net);
    struct installed *s=calloc(1,sizeof(*s));assert(s);
    struct pci_func bridge={.class_code=6,.subclass=0x80,.dev=7};static struct ndp_manifest fbus,fnet;
    strcpy(fbus.hardware_id,"PCI\\VEN_10DE&DEV_00DF");strcpy(fnet.hardware_id,R32_NET_ID);
    struct ndp_manifest *keep1=r26_found[1],*keep2=r26_found[2];r26_found[1]=&fbus;r26_found[2]=&fnet;
    r32_child_bus_ids[0]="R32\\CHILDBUS";r32_child_bus_ids[1]=0;unsigned lookups=r32_child_bus_lookups;
    const unsigned protocol_lookups=r30_lookups;                    /* round 30's case counts its own */
    assert(lookup(s,&bridge) && s->child_bus_count==1 && r32_child_bus_lookups==lookups+1 &&
           !strcmp(s->child_bus[0].package->hardware_id,"R32\\CHILDBUS"));
    ndis_package_release(s->package);s->package=0;
    r32_child_bus_ids[0]=0;assert(lookup(s,&bridge) && !s->child_bus_count);        /* removed: released, none */
    ndis_package_release(s->package);ndis_package_release(s->bus_package);free(s);r26_found[1]=keep1;r26_found[2]=keep2;
    r30_lookups=protocol_lookups;
    puts("PASS round 32 children tree: Device Manager's page in the PnP manager's order with parents and reported counts, "
         "a child bus named by its package with its own problem, the network child on a grandchild, lookup of the bus "
         "packages below the function");
}
/* fx-ndis round 28 (lead decision 1): a child package removed from Device
 * Manager. The host of a disabled child (or a child with a problem) is
 * replaceable; after the removal the rescan stops it in order and starts it
 * again with the bus alone, as Windows keeps the bus with the child shown
 * as a device without a driver. */
static unsigned r28_retries,r28_starts;
/* ndis_installed_control's Enable of a stopped (skipped) host: the committed
 * packages looked up again, the attempt retried, the activation started. */
static int r28_restart(const struct pci_func *p,bool enabled)
{
    assert(p==&card.pci && enabled && card.activation.state==NDIS_ACT_SKIPPED);
    struct ndp_manifest *old=card.package;card.package=0;
    if(!lookup(&card,p)) { card.package=old;return -ENODEV; }
    ndis_package_release(old);r28_retries++;r28_starts++;card.activation.state=NDIS_ACT_STARTING;return 0;
}
static void round28_child_removed(void)
{
    struct installed *saved=installed[0];installed[0]=&card;
    struct ndp_manifest *saved_package=card.package;
    static struct ndp_manifest bus_found,child_found;
    strcpy(bus_found.hardware_id,"PCI\\VEN_10DE&DEV_00DF");strcpy(child_found.hardware_id,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF");
    card.pci=(struct pci_func){.bus=0,.dev=5,.fn=0,.class_code=6,.subclass=0x80};
    card.bus_package=r26_package(NDP_KIND_BUS,bus_found.hardware_id);card.package=r26_package(NDP_KIND_CHILD,child_found.hardware_id);
    card.bus_only=false;card.control_busy=false;card.native.netif=NULL;
    /* A child with a problem is replaceable (its miniport does not run); a running child is not. */
    card.activation.state=NDIS_ACT_BUS;card.native.host.state=NDIS_HOST_LIVE;
    assert(ndis_installed_replaceable(&card.pci));
    card.control_busy=true;assert(!ndis_installed_replaceable(&card.pci));card.control_busy=false;
    card.activation.state=NDIS_ACT_READY;assert(!ndis_installed_replaceable(&card.pci));
    /* The child package still installed, or a running child: nothing happens. */
    r26_found[0]=0;r26_found[1]=&bus_found;r26_found[2]=&child_found;unsigned stops=host_stops;
    card.activation.state=NDIS_ACT_DISABLED;child_removed_with(r28_restart);
    assert(host_stops==stops && !r28_starts && card.package->tail.kind==NDP_KIND_CHILD);
    r26_found[2]=0;card.activation.state=NDIS_ACT_READY;child_removed_with(r28_restart);assert(host_stops==stops && !r28_starts);
    /* Removed while disabled: the miniport (halted) unloads, the host stops, the bus alone starts again. */
    card.activation.state=NDIS_ACT_DISABLED;card.native.miniport.state=NDIS_MP_STOPPED;unsigned u=unloads;
    child_removed_with(r28_restart);
    assert(host_stops==stops+1 && unloads==u+1 && r28_retries==1 && r28_starts==1 && card.activation.state==NDIS_ACT_STARTING);
    assert(card.bus_only && !card.bus_package && card.package->tail.kind==NDP_KIND_BUS && !strncmp(card.path,"/System/drivers/k1/",19));
    /* A bus running alone is not touched again. */
    card.activation.state=NDIS_ACT_BUS;card.native.host.state=NDIS_HOST_LIVE;child_removed_with(r28_restart);assert(r28_starts==1);
    /* Removed while the child had a problem (NDIS_ACT_BUS): the same restart. */
    free(card.package);card.bus_only=false;card.bus_package=r26_package(NDP_KIND_BUS,bus_found.hardware_id);
    card.package=r26_package(NDP_KIND_CHILD,child_found.hardware_id);card.native.miniport.state=NDIS_MP_STOPPED;
    child_removed_with(r28_restart);
    assert(host_stops==stops+2 && r28_starts==2 && card.bus_only && card.package->tail.kind==NDP_KIND_BUS);
    /* A stop that fails (an unload hang) is a contained fault; no restart. */
    free(card.package);card.bus_only=false;card.bus_package=r26_package(NDP_KIND_BUS,bus_found.hardware_id);
    card.package=r26_package(NDP_KIND_CHILD,child_found.hardware_id);card.activation.state=NDIS_ACT_DISABLED;
    card.native.host.state=NDIS_HOST_LIVE;unload_result=-5;unsigned f=faults;
    child_removed_with(r28_restart);assert(faults==f+1 && r28_starts==2 && card.activation.state==NDIS_ACT_FAILED);unload_result=0;
    free(card.package);free(card.bus_package);card.bus_package=0;card.bus_only=false;
    card.activation.state=NDIS_ACT_NEW;card.native.host.state=NDIS_HOST_NEW;card.native.miniport.state=NDIS_MP_NEW;
    r26_found[1]=0;installed[0]=saved;card.package=saved_package;
    puts("PASS round 28 child removal: a child with a problem is replaceable, a running one is not; after its package is "
         "removed the host stops in order and the bus starts again alone; installed child, running child and bus-only hosts untouched; "
         "an unload hang is a contained fault");
}
/* fx-ndis round 28 (lead decision 5): the host's two records: the bus package's (the bus driver's own values)
 * restored first, then the child package's; each stored when its own sequence moved, blocked on its own. */
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return calloc(1,bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
static char r28_log[8][80];static unsigned r28_logged;static int r28_load[2],r28_store[2],r31_load_other;static bool r28_alone;
static void r28_note(const char *what,const char *package,unsigned part)
{ if(r28_logged<8) snprintf(r28_log[r28_logged],80,"%s %s %u",what,package,part);r28_logged++; }
int ndis_native_config_record_part(struct ndis_native *n,unsigned part,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes)
{ assert(n==&card.native && cap>=1 && seal);out[0]=(uint8_t)part;*bytes=1;return 1; }
/* Round 31: the part sequences (as native_ndis.c keeps them). */
static uint32_t *r31_sequence(struct ndis_native *n,unsigned part,bool persisted)
{
    if(part>=NDIS_CONFIG_PART_MEMBER(0)) return persisted?&n->config_member_persisted[part-NDIS_CONFIG_PART_MEMBER(0)]:   /* round 33 */
                                                           &n->config_member_sequence[part-NDIS_CONFIG_PART_MEMBER(0)];
    if(part>=NDIS_CONFIG_PART_COMPONENT(0)) return persisted?&n->config_component_persisted[part-2]:&n->config_component_sequence[part-2];
    if(part==NDIS_CONFIG_PART_BUS) return persisted?&n->config_bus_persisted:&n->config_bus_sequence;
    return persisted?&n->config_persisted:&n->config_sequence;
}
uint32_t ndis_native_config_part_sequence(struct ndis_native *n,unsigned part,bool persisted) { return *r31_sequence(n,part,persisted); }
void ndis_native_config_part_persisted(struct ndis_native *n,unsigned part,uint32_t sequence) { *r31_sequence(n,part,true)=sequence; }
int ndis_native_config_restore_part(struct ndis_native *n,unsigned part,const uint8_t seal[32],const uint8_t *record,size_t bytes)
{
    assert(n==&card.native && bytes==1 && record[0]==seal[0]);
    r28_note("restore",part>=NDIS_CONFIG_PART_MEMBER(0)?"member":part>=2?"component":part?"bus":"own",part);return 1;   /* round 33: members */
}
static int r33c_member_store;   /* round 33 (agent C): a team member's own record */
int sysvc_pack_config_load(const char *package,const uint8_t seal[32],void *out,size_t cap,size_t *bytes)
{
    assert(cap==NDIS_CONFIG_RECORD_MAX);const bool bus=!strcmp(package,"nvnetbus-00-05-0");
    r28_note("load",package,bus);if(r28_load[bus]) return r28_load[bus];
    if(r31_load_other && !strcmp(package,"other-proto")) return r31_load_other;   /* round 31: one protocol's record */
    ((uint8_t *)out)[0]=seal[0];*bytes=1;return 0;
}
int sysvc_pack_config_store(const char *package,const uint8_t seal[32],const void *record,size_t bytes)
{
    const bool bus=!strcmp(package,"nvnetbus-00-05-0");(void)seal;
    if(!strncmp(package,"e100b-",6)) {                                  /* round 33: a team member's own record */
        assert(bytes==1 && ((const uint8_t *)record)[0]==NDIS_CONFIG_PART_MEMBER(0));
        r28_note("store",package,((const uint8_t *)record)[0]);return r33c_member_store;
    }
    if(!strcmp(package,"ansp2kxp-iansprotocol") || !strcmp(package,"other-proto")) {           /* round 31: a protocol's own record */
        assert(bytes==1 && ((const uint8_t *)record)[0]==NDIS_CONFIG_PART_COMPONENT(package[0]=='o'?1u:0u));
        r28_note("store",package,((const uint8_t *)record)[0]);return 0;
    }
    assert(bytes==1 && ((const uint8_t *)record)[0]==(bus && !r28_alone?NDIS_CONFIG_PART_BUS:NDIS_CONFIG_PART_OWN));
    r28_note("store",package,bus);return r28_store[bus];
}
static void round28_config(void)
{
    struct ndp_manifest *saved=card.package;
    struct ndp_manifest *bus=r26_package(NDP_KIND_BUS,"PCI\\VEN_10DE&DEV_00DF"),*child=r26_package(NDP_KIND_CHILD,"X\\Y");
    strcpy(bus->package,"nvnetbus-00-05-0");strcpy(child->package,"nvenetfd-00-05-0");bus->seal[0]=0xb;child->seal[0]=0xc;
    card.package=child;card.bus_package=bus;card.config_blocked=card.bus_config_blocked=false;card.config_retry=0;
    /* Restore: the bus record, then the child's. */
    r28_logged=0;assert(restore_config(&card) && r28_logged==4);
    assert(!strcmp(r28_log[0],"load nvnetbus-00-05-0 1") && !strcmp(r28_log[1],"restore bus 1") &&
           !strcmp(r28_log[2],"load nvenetfd-00-05-0 0") && !strcmp(r28_log[3],"restore own 0"));
    /* No bus record yet (ENOENT): nothing blocked; an unreadable one blocks only the bus driver's values. */
    r28_load[1]=-ENOENT;r28_logged=0;assert(restore_config(&card) && r28_logged==3 && !card.bus_config_blocked);
    r28_load[1]=-EIO;r28_logged=0;assert(restore_config(&card) && card.bus_config_blocked && !card.config_blocked);
    r28_load[1]=0;card.bus_config_blocked=false;
    /* Persist: each record when its own sequence moved. */
    struct ndis_native *n=&card.native;n->config_sequence=n->config_persisted=4;n->config_bus_sequence=2;n->config_bus_persisted=1;
    r28_logged=0;persist_config(&card,10);
    assert(r28_logged==1 && !strcmp(r28_log[0],"store nvnetbus-00-05-0 1") && n->config_bus_persisted==2);
    n->config_sequence=5;n->config_bus_sequence=3;r28_logged=0;persist_config(&card,10);assert(!r28_logged);   /* once a second */
    r28_logged=0;persist_config(&card,2000000);
    assert(r28_logged==2 && !strcmp(r28_log[0],"store nvnetbus-00-05-0 1") && !strcmp(r28_log[1],"store nvenetfd-00-05-0 0") &&
           n->config_persisted==5 && n->config_bus_persisted==3);
    /* A replaced bus package (ESTALE) ends only the bus driver's persistence. */
    n->config_sequence=6;n->config_bus_sequence=4;r28_store[1]=-ESTALE;r28_logged=0;persist_config(&card,4000000);
    assert(card.bus_config_blocked && !card.config_blocked && n->config_persisted==6 && n->config_bus_persisted==3);
    n->config_bus_sequence=5;n->config_sequence=7;r28_logged=0;persist_config(&card,6000000);
    assert(r28_logged==1 && !strcmp(r28_log[0],"store nvenetfd-00-05-0 0"));
    /* A bus running alone: one record, its own (the bus package as the host's package). */
    card.bus_package=0;card.package=bus;card.config_blocked=card.bus_config_blocked=false;r28_store[1]=0;r28_alone=true;
    r28_logged=0;assert(restore_config(&card) && r28_logged==2 && !strcmp(r28_log[0],"load nvnetbus-00-05-0 1") && !strcmp(r28_log[1],"restore own 0"));
    n->config_sequence=8;r28_logged=0;persist_config(&card,8000000);assert(r28_logged==1 && n->config_persisted==8);
    memset(n,0,sizeof(*n));card.config_retry=0;card.package=saved;free(bus);free(child);r28_alone=false;
    puts("PASS round 28 written values: the bus package's record restored before the child's, each stored on its own "
         "sequence and blocked on its own (unreadable, replaced), one record when the bus runs alone");
}
/* fx-ndis round 30 (Intel ANS stage (b)): the protocol driver's DriverEntry in the adapter's host after the
 * adapter is published, with its own DRIVER_OBJECT and service key; failure keeps the adapter, a hang stops the host. */
static struct ndis_native_module module_r30;static unsigned r30_dispatch_inits;
static char r30_started[4][NDIS_BIND_NAME];static unsigned r30_adds,r30_starts;
int ndis_bind_instance_add(struct ndis_binding *e,const char *name,uint32_t medium)
{ assert(e==&card.native.binding && !medium && strlen(name)<NDIS_BIND_NAME);r30_adds++;return 1; }
int ndis_bind_instance_started(struct ndis_binding *e,const char *name,bool started)
{ assert(e==&card.native.binding && started && r30_starts<4);strcpy(r30_started[r30_starts++],name);return 1; }
/* A protocol record whose per-binding key for the adapter lists its virtual miniports. */
static struct ndp_manifest *r30_bindings(uint32_t type,const char *data,uint32_t bytes)
{
    struct ndp_build b={0};
    assert(!ndp_build_put(&b,0,"binding/{AAAA}","UpperBindings",type,(const uint8_t *)data,bytes));
    assert(!ndp_build_put(&b,1,"binding/{OTHER}","UpperBindings",NDP_STRING,(const uint8_t *)"\\Device\\{X}",sizeof("\\Device\\{X}")));
    struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);header.tail.kind=NDP_KIND_PROTOCOL;header.file_count=1;
    strcpy(header.service,"iANSProtocol");strcpy(header.files[0].name,"ianswxp.sys");
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);return m;
}
void ndis_nt_driver_dispatch_init(const struct ndis_nt_services *v,uint8_t object[NDIS_NT_DRIVER_OBJECT]) { (void)object;assert(v==&card.native.services);r30_dispatch_inits++; }
#define PROTO (card.component[0])
static void round30_protocol(void)
{
    struct ndp_manifest *own=card.package;bool own_bus_only=card.bus_only;
    card.bus_only=false;r30_protocol=true;r30_virtual=true;
    components(&card);
    assert(r30_lookups==1 && card.component_count==1 && PROTO.package && PROTO.virtual_package && PROTO.phase==0 && !strcmp(PROTO.path+strlen(PROTO.path)-11,"ianswxp.sys"));
    /* A bus running alone binds no protocol. */
    card.bus_only=true;components(&card);assert(r30_lookups==1 && !card.component_count && !PROTO.package && !PROTO.virtual_package);
    card.bus_only=false;components(&card);assert(r30_lookups==2 && PROTO.package);
    parameters(&card);assert(card.native.ndis.component_count==1 && card.native.ndis.component[0].protocol==PROTO.package &&
                             card.native.ndis.component[0].virtual_package==PROTO.virtual_package);
    card.native.host.state=NDIS_HOST_LIVE;card.native.nt.ops.write=write_path;
    strcpy(module_r30.name,"IANSWXP.SYS");module_r30.image.pe.base=0x01800000u;module_r30.image.pe.size=0x40000;module_r30.image.pe.entry=0x1234;
    card.native.modules[0]=&module_r30;card.native.module_count=1;
    /* Loaded: DriverEntry(DriverObject, RegistryPath) at the module's entry, the component wrapper armed. */
    dll_calls=0;dll_status[0]=0;polls=0;dll_answer_after=0;PROTO.phase=1;
    assert(protocols_pending(&card));protocol_step(&card);
    assert(PROTO.phase==2 && dll_calls==1 && dll_routines[0]==0x01801234u && card.native.ndis.component_entry==1 && r30_dispatch_inits==1);
    assert(card.native.ndis.component[0].driver);
    static const char want[]="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\iANSProtocol";
    assert(dll_paths[0]==0x10000 && path_text[0]==(sizeof(want)-1)*2);
    for(unsigned i=0;i<sizeof(want);i++) assert(path_text[8+2*i]==(uint8_t)want[i] && !path_text[9+2*i]);
    protocol_step(&card);assert(PROTO.phase==3 && !card.native.ndis.component_entry && card.native.host.state==NDIS_HOST_LIVE);
    assert(card.native.ndis.component[0].entered && !protocols_pending(&card));
    assert(!r30_starts);                     /* no "binding/<adapter>" UpperBindings in that record */
    /* Its per-binding key lists two virtual miniports (MULTI_SZ, a non-device name skipped): PnP starts both. */
    strcpy(card.native.upper.name,"\\Device\\{AAAA}");
    static const char multi[]="\\Device\\{V1}\0junk\0\\Device\\{V2}\0";
    struct ndp_manifest *plain=PROTO.package;PROTO.package=r30_bindings(NDP_MULTI_STRING,multi,sizeof(multi));
    assert(root_instances(&card,0)==2 && r30_adds==2 && !strcmp(r30_started[0],"\\Device\\{V1}") && !strcmp(r30_started[1],"\\Device\\{V2}"));
    /* Without the virtual package no devnode has a driver: none starts. */
    struct ndp_manifest *virtual=PROTO.virtual_package;PROTO.virtual_package=0;r30_starts=0;
    assert(root_instances(&card,0)==0 && !r30_starts);PROTO.virtual_package=virtual;
    /* A REG_SZ value names one. */
    free(PROTO.package);PROTO.package=r30_bindings(NDP_STRING,"\\Device\\{V3}",sizeof("\\Device\\{V3}"));
    assert(root_instances(&card,0)==1 && !strcmp(r30_started[0],"\\Device\\{V3}"));
    free(PROTO.package);PROTO.package=plain;r30_starts=0;card.native.upper.name[0]=0;
    /* A failure status: the protocol is not loaded, the adapter keeps running; no unload will follow. */
    dll_calls=0;dll_status[0]=0xc0000001u;PROTO.phase=1;unsigned stops=host_stops;card.native.ndis.component[0].unload=0x01801500u;
    protocol_step(&card);protocol_step(&card);
    assert(PROTO.phase==4 && host_stops==stops && card.native.host.state==NDIS_HOST_LIVE && !card.native.ndis.component_entry);
    assert(!card.native.ndis.component[0].unload);
    /* No answer within 5 s: a hang, contained by stopping the host. */
    dll_calls=0;dll_status[0]=0;dll_answer_after=UINT32_MAX;PROTO.phase=1;
    protocol_step(&card);protocol_step(&card);assert(PROTO.phase==2);
    clock_us+=NDIS_PROTOCOL_ENTRY_US;protocol_step(&card);
    assert(PROTO.phase==4 && host_stops==stops+1 && card.native.host.state!=NDIS_HOST_LIVE);
    /* The image is not among the host's modules: not started, nothing queued. */
    card.native.host.state=NDIS_HOST_LIVE;card.native.module_count=0;dll_calls=0;PROTO.phase=1;
    protocol_step(&card);assert(PROTO.phase==4 && !dll_calls);
    card.native.modules[0]=0;card.native.nt.ops.write=0;card.native.host.state=NDIS_HOST_NEW;
    memset(card.native.ndis.component,0,sizeof(card.native.ndis.component));card.native.ndis.component_count=0;
    r30_protocol=r30_virtual=false;components(&card);card.package=own;card.bus_only=own_bus_only;
    puts("PASS round 30 protocol in the adapter's host: found for the adapter's package (not for a bus alone), DriverEntry at its module's "
         "entry with its own service key and wrapper, its per-binding UpperBindings started as root-enumerated virtual miniports "
         "(only with the virtual package installed), failure keeps the adapter, a 5 s hang stops the host, a missing image starts nothing");
}
/* fx-ndis round 31 (lead decisions 2 and 5): two protocols bind the adapter: each its own component, DriverEntries
 * one at a time in their order (the wrapper is the running one's), one failing keeps the other and the adapter;
 * each protocol's written values restored from and stored in its own record; the busy check covers both. */
static struct ndis_native_module module_r31;
static void round31_protocols(void)
{
    struct ndp_manifest *own=card.package;bool own_bus_only=card.bus_only;
    card.bus_only=false;r30_protocol=true;r30_virtual=true;r30_protocols=2;
    components(&card);
    assert(card.component_count==2 && card.component[0].virtual_package && !card.component[1].virtual_package);
    assert(!strcmp(card.component[1].package->service,"Other") && !strcmp(card.component[1].path,"/System/drivers/other-proto/other.sys"));
    parameters(&card);assert(card.native.ndis.component_count==2 && card.native.ndis.component[1].protocol==card.component[1].package);
    card.native.host.state=NDIS_HOST_LIVE;card.native.nt.ops.write=write_path;
    strcpy(module_r30.name,"IANSWXP.SYS");module_r30.image.pe.base=0x01800000u;module_r30.image.pe.size=0x40000;module_r30.image.pe.entry=0x1234;
    strcpy(module_r31.name,"OTHER.SYS");module_r31.image.pe.base=0x01900000u;module_r31.image.pe.size=0x20000;module_r31.image.pe.entry=0x2000;
    card.native.modules[0]=&module_r30;card.native.modules[1]=&module_r31;card.native.module_count=2;
    /* The first protocol's DriverEntry fails, the second then enters; never both at once. */
    dll_calls=0;polls=0;dll_answer_after=0;dll_status[0]=0xc0000001u;dll_status[1]=0;card.component[0].phase=card.component[1].phase=1;
    unsigned stops=host_stops;
    assert(protocol_step(&card) && card.component[0].phase==2 && card.component[1].phase==1 && card.native.ndis.component_entry==1);
    assert(protocol_step(&card) && card.component[0].phase==4 && !card.native.ndis.component_entry);
    assert(protocol_step(&card) && card.component[1].phase==2 && card.native.ndis.component_entry==2 && dll_routines[1]==0x01902000u);
    assert(protocol_step(&card) && card.component[1].phase==3 && card.native.ndis.component[1].entered && !card.native.ndis.component[0].entered);
    assert(!protocols_pending(&card) && !protocol_step(&card) && host_stops==stops && card.native.host.state==NDIS_HOST_LIVE);
    /* The busy check (round 32: only a component in transition, DriverEntry
     * running or a removal running; an entered one leaves at once). */
    installed[1]=&card;assert(!ndis_installed_components_busy());
    card.component[1].phase=2;assert(ndis_installed_components_busy());card.component[1].phase=5;assert(ndis_installed_components_busy());
    card.native.host.state=NDIS_HOST_QUARANTINED;assert(!ndis_installed_components_busy());
    card.component[1].phase=3;card.native.host.state=NDIS_HOST_LIVE;installed[1]=0;
    /* Written values: each protocol's record restored (before the adapter's), each stored on its own sequence. */
    card.config_blocked=card.component[0].config_blocked=card.component[1].config_blocked=false;card.config_retry=0;
    card.package->seal[0]=0;strcpy(card.package->package,"e1000-00-03-0");
    r28_logged=0;assert(restore_config(&card) && r28_logged==6);
    assert(!strcmp(r28_log[0],"load ansp2kxp-iansprotocol 0") && !strcmp(r28_log[1],"restore component 2") &&
           !strcmp(r28_log[2],"load other-proto 0") && !strcmp(r28_log[3],"restore component 3") && !strcmp(r28_log[5],"restore own 0"));
    struct ndis_native *n=&card.native;n->config_component_sequence[1]=3;r28_logged=0;persist_config(&card,10);
    assert(r28_logged==1 && !strcmp(r28_log[0],"store other-proto 3") && n->config_component_persisted[1]==3);
    n->config_component_sequence[0]=1;n->config_sequence=n->config_persisted+1;r28_logged=0;persist_config(&card,3000000);
    assert(r28_logged==2 && !strcmp(r28_log[0],"store ansp2kxp-iansprotocol 2") && n->config_component_persisted[0]==1);
    /* An unreadable protocol record blocks only that protocol's persistence. */
    r31_load_other=-EIO;card.config_blocked=false;r28_logged=0;assert(restore_config(&card));
    assert(!card.component[0].config_blocked && card.component[1].config_blocked && !card.config_blocked);
    r31_load_other=0;
    memset(n->config_component_sequence,0,sizeof(n->config_component_sequence));memset(n->config_component_persisted,0,sizeof(n->config_component_persisted));
    n->config_sequence=n->config_persisted=0;card.config_retry=0;
    card.native.modules[0]=card.native.modules[1]=0;card.native.module_count=0;card.native.nt.ops.write=0;card.native.host.state=NDIS_HOST_NEW;
    memset(card.native.ndis.component,0,sizeof(card.native.ndis.component));card.native.ndis.component_count=0;
    r30_protocol=r30_virtual=false;r30_protocols=1;components(&card);card.package=own;card.bus_only=own_bus_only;
    puts("PASS round 31 protocols per host: two components in package order, DriverEntries one at a time (a failed one kept apart), "
         "busy while entered, each protocol's written values restored from and stored in its own record, blocked on its own");
}
/* fx-ndis round 32 (hot binding): the installed worker's side. A protocol whose package is removed leaves the
 * running host at once (the native removal scripted here; native_test.c runs the real one); one installed
 * while the adapter runs is loaded into it with the export driver it needs, its record restored, then its
 * DriverEntry; a load that fails is remembered, not retried; a replaced package (another seal) is removed,
 * then loaded; busy only during a transition. */
static bool r32_dll;static int r32_load_ok=1,r32_remove_eagain,r32_remove_result;static unsigned r32_loads,r32_removes,r32_clears,r32_unloads,r32_deps;
int ndis_package_read_file(const struct ndp_manifest *m,unsigned index,void *out,uint32_t bytes)
{ assert(m && (r15_active || !index) && bytes==r32_bytes);memset(out,0x90,bytes);return 1; }
int ndis_package_driver_file(const struct ndp_manifest *m,const char *relative,uint32_t offset,void *out,uint32_t bytes,uint32_t *size)
{ (void)m;assert(!offset);if(strcmp(relative,"DEP.SYS")) return -ENOENT;*size=64;if(out) memset(out,0xcc,bytes<64?bytes:64);return 0; }
int ndis_module_plan(const char *root,const void *file,uint32_t bytes,int (*fetch)(void *,const char *,const void **,uint32_t *),
                     void *ctx,struct ndis_module_plan *out,const char **why)
{
    (void)fetch;(void)ctx;(void)why;assert(root && file && bytes==r32_bytes);memset(out,0,sizeof(*out));
    for(unsigned i=0;i<r32_deps;i++) strcpy(out->name[out->count++],"DEP.SYS");
    return 1;
}
uint32_t ndis_net_resident_pages(void) { return 0; }
int ndis_native_modules_load(struct ndis_native *n,const struct ndis_native_module_source *s,unsigned count,uint32_t budget,unsigned *index)
{
    assert(n==&card.native && budget==NDIS_NET_BUDGET_PAGES*4096u && count && count<=2);r32_loads++;
    if(!r32_load_ok) return 0;
    for(unsigned i=0;i<count;i++) {
        unsigned slot=0;while(slot<n->module_count && n->modules[slot]) slot++;
        if(slot==n->module_count) n->module_count++;
        assert(slot<NDIS_HOST_MODULES && s[i].module && s[i].bytes);
        assert(ndis_module_name(s[i].name,s[i].module->name));n->modules[slot]=s[i].module;index[i]=slot;
        if(r32_dll && !strcmp(s[i].module->name,"DEP.SYS")) r32_dll_image=&s[i].module->image;
    }
    return 1;
}
int ndis_native_module_unload(struct ndis_native *n,unsigned i) { assert(n==&card.native && n->modules[i]);n->modules[i]=0;r32_unloads++;return 1; }
int ndis_native_component_remove(struct ndis_native *n,unsigned c,uint64_t now)
{
    (void)now;assert(n==&card.native && c<n->ndis.component_count);r32_removes++;
    if(r32_remove_eagain) { r32_remove_eagain--;return -EAGAIN; }
    if(r32_remove_result) { n->host.state=NDIS_HOST_QUARANTINED;return r32_remove_result; }
    if(n->component_module[c]>=0) n->modules[n->component_module[c]]=0;
    memset(&n->ndis.component[c],0,sizeof(n->ndis.component[c]));n->component_module[c]=-1;return 0;
}
int ndis_native_config_member_split(struct ndis_native *n,unsigned k,struct ndis_native *to)
{ assert(n==&card.native && k<card.team_count && to==&card.team[k]->native && config_saved(&card));return 1; }
void ndis_native_config_part_clear(struct ndis_native *n,unsigned part) { assert(n==&card.native && part>=NDIS_CONFIG_PART_COMPONENT(0));r32_clears++; }
static void round32_hot_binding(void)
{
    struct ndp_manifest *own=card.package;bool own_bus_only=card.bus_only;struct ndis_native *n=&card.native;
    card.bus_only=false;r30_protocol=true;r30_virtual=false;r30_protocols=1;r32_bytes=4096;r32_seal=0;
    components(&card);parameters(&card);
    n->host.state=NDIS_HOST_LIVE;n->nt.ops.write=write_path;card.control_busy=false;
    strcpy(module_r30.name,"IANSWXP.SYS");n->modules[0]=&module_r30;n->module_count=1;n->component_module[0]=0;
    PROTO.phase=3;n->ndis.component[0].entered=true;installed[1]=&card;
    /* Unchanged packages: nothing moves. */
    card.components_dirty=true;components_refresh(&card);
    assert(!card.components_dirty && !PROTO.remove && !components_removing(&card) && !r32_loads && !ndis_installed_components_busy());
    /* Its package removed: it leaves the running host (the store is not held off any more). */
    r30_protocol=false;card.components_dirty=true;components_refresh(&card);
    assert(PROTO.remove && card.components_dirty && components_removing(&card) && !ndis_installed_components_busy());
    r32_remove_eagain=2;n->config_component_sequence[0]=n->config_component_persisted[0]=0;r28_logged=0;
    component_remove_step(&card);
    assert(PROTO.phase==5 && card.control_busy && r32_removes==1 && ndis_installed_components_busy() && !admin(&card,true));
    component_remove_step(&card);component_remove_step(&card);
    assert(r32_removes==3 && !card.control_busy && !PROTO.package && !card.component_count && !n->ndis.component_count && r32_clears==1);
    assert(!r28_logged && !ndis_installed_components_busy() && card.components_dirty && !components_removing(&card) && !n->modules[0]);
    /* Installed again with a new seal: loaded with the export driver it needs, its record, then its DriverEntry. */
    r30_protocol=true;r32_seal=1;r32_deps=1;r28_logged=0;card.components_dirty=true;components_refresh(&card);
    assert(r32_loads==1 && PROTO.phase==1 && card.component_count==1 && n->ndis.component_count==1 && n->ndis.component[0].protocol==PROTO.package);
    assert(n->modules[0] && n->modules[1] && !strcmp(n->modules[0]->name,"DEP.SYS") && !strcmp(n->modules[1]->name,"IANSWXP.SYS"));
    assert(n->component_module[0]==1 && card.module[0]==n->modules[0] && card.module[1]==n->modules[1] && card.components_dirty);
    assert(r28_logged==2 && !strcmp(r28_log[0],"load ansp2kxp-iansprotocol 0") && !strcmp(r28_log[1],"restore component 2"));
    assert(ndis_installed_components_busy() && protocols_pending(&card));
    n->modules[1]->image.pe.base=0x01800000u;n->modules[1]->image.pe.entry=0x1234;
    dll_calls=0;dll_status[0]=0;polls=0;dll_answer_after=0;
    assert(protocol_step(&card) && PROTO.phase==2 && dll_routines[0]==0x01801234u && n->ndis.component_entry==1);
    assert(protocol_step(&card) && PROTO.phase==3 && n->ndis.component[0].entered && !ndis_installed_components_busy());
    /* A second protocol whose load fails: kept as failed, not retried until its package changes. */
    r30_protocols=2;r32_load_ok=0;card.components_dirty=true;components_refresh(&card);
    assert(r32_loads==2 && card.component[1].phase==4 && card.component[1].package && card.component_count==2 && n->component_module[1]==-1);
    card.components_dirty=true;components_refresh(&card);assert(r32_loads==2 && !components_removing(&card));
    /* Both replaced (other seals): removed first (the failed one without a native removal), then loaded one at a time. */
    r32_load_ok=1;r32_seal=2;r32_deps=0;card.components_dirty=true;components_refresh(&card);
    assert(PROTO.remove && card.component[1].remove && components_removing(&card) && card.components_dirty);
    unsigned removes=r32_removes;
    component_remove_step(&card);assert(r32_removes==removes+1 && !PROTO.package && card.component_count==2);
    component_remove_step(&card);assert(r32_removes==removes+1 && !card.component[1].package && !card.component_count);
    components_refresh(&card);assert(r32_loads==3 && PROTO.phase==1 && card.components_dirty);
    PROTO.phase=3;components_refresh(&card);assert(r32_loads==4 && card.component[1].phase==1 && card.component_count==2);
    card.component[1].phase=3;
    /* An export driver whose DllInitialize fails: that load is undone (both images), the host runs on. */
    {
        struct ndis_protocol_package list[NDIS_BIND_PROTOCOLS];memset(list,0,sizeof(list));
        r32_seal=7;r32_deps=1;r32_dll=true;assert(ndis_package_protocols_for(card.package,list,NDIS_BIND_PROTOCOLS)==2);
        strcpy(list[1].protocol->files[0].name,"third.sys");      /* an image the host does not hold yet */
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strcmp(n->modules[i]->name,"DEP.SYS")) n->modules[i]=0;   /* nor its export driver */
        dll_calls=0;dll_status[0]=0xc0000001u;polls=0;dll_answer_after=0;unsigned unloads=r32_unloads,stops=host_stops;
        assert(!component_load(&card,2,&list[1]) && dll_calls==1 && dll_routines[0]==0x601000u && r32_unloads==unloads+2);
        assert(host_stops==stops && n->host.state==NDIS_HOST_LIVE && !card.component[2].package && list[1].protocol);
        for(unsigned i=0;i<2;i++) ndis_package_release(list[i].protocol);
        r32_dll=false;r32_dll_image=0;r32_seal=2;r32_deps=0;dll_status[0]=0;
    }
    /* A removal whose host stops: the transition ends, the stop is the fault path's. */
    r30_protocols=1;card.components_dirty=true;components_refresh(&card);assert(card.component[1].remove);
    r32_remove_result=-EIO;component_remove_step(&card);
    assert(!card.control_busy && card.component[1].phase==5 && n->host.state!=NDIS_HOST_LIVE && !ndis_installed_components_busy());
    card.control_busy=true;component_abort(&card);assert(card.component[1].phase==4 && !card.control_busy);   /* the worker's stop path */
    r32_remove_result=0;
    /* Clean up. */
    installed[1]=0;
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) {
        ndis_package_release(card.component[c].package);ndis_package_release(card.component[c].virtual_package);
        memset(&card.component[c],0,sizeof(card.component[c]));
    }
    card.component_count=0;
    for(unsigned i=0;i<NDIS_HOST_MODULES;i++) { free(card.module[i]);card.module[i]=0; }
    memset(n->modules,0,sizeof(n->modules));n->module_count=0;n->nt.ops.write=0;n->host.state=NDIS_HOST_NEW;
    memset(n->ndis.component,0,sizeof(n->ndis.component));n->ndis.component_count=0;
    r30_protocol=r30_virtual=false;r30_protocols=1;r32_seal=0;r32_bytes=0;r32_deps=0;card.components_dirty=false;
    components(&card);card.package=own;card.bus_only=own_bus_only;
    puts("PASS round 32 hot binding in the installed worker: removal at once, load into the running host with its export "
         "driver and record then DriverEntry, failed load remembered, replacement removed then loaded, busy only in transition");
}
/* fx-ndis round 32 (teams, round 31 lead decision 1). */
#include "tests/host/ndis/r32_teams_installed.inc"
/* fx-ndis round 33 (lead decision 4, agent C): mixed-driver teams, per-device records. */
#include "tests/host/ndis/r33c_teams_installed.inc"
/* fx-ndis round 33 (lead decisions 2 and 7, agent A). */
#include "tests/host/ndis/r33a_release.inc"
/* fx-ndis round 33 (agent B, decision 3c): a devnode bus package replaced in place. */
#include "tests/host/ndis/r33b_installed.inc"
static void round34_release_snapshot(void)
{
    struct installed *newcomer=calloc(1,sizeof(*newcomer));assert(newcomer);
    uint64_t saved=release_until;release_until=clock_us+NDIS_RELEASE_HOLD_US;
    components(newcomer);
    assert(newcomer->components_dirty && !newcomer->component_count);
    release_until=saved;free(newcomer);
    puts("PASS round 34 a new host defers its component snapshot during package release");
}
static struct ndis_isa_device r34_node;
static unsigned r34_isa_nodes,r34_pins;
unsigned ndis_isa_count(void) { return r34_isa_nodes; }
const struct ndis_isa_device *ndis_isa_get(unsigned i) { return i<r34_isa_nodes?&r34_node:NULL; }
void ndis_isa_pin(unsigned i) { assert(i<r34_isa_nodes);r34_pins++; }
static void round34_isa_inventory(void)
{
    memset(&r34_node,0,sizeof(r34_node));
    assert(ndis_isa_root_identity(&r34_node.id,"*PNP80D6",7));r34_node.source=7;r34_isa_nodes=1;
    struct ciuki_isa_device row={.index=0};
    struct installed *was[NDIS_HOST_MAX];memcpy(was,installed,sizeof(was));memset(installed,0,sizeof(installed));
    assert(!ndis_installed_isa_query(&row) && row.total==1 && row.device.state==CIUKI_DEVICE_READY &&
        row.device.id==CIUKI_ISA_DEVICE_BASE && row.device.bus==NDP_DEVICE_NONPCI && row.device.slot==NDIS_ISA_ROOT &&
        row.device.function==7 && !strcmp(row.hardware_ids,"*PNP80D6"));
    struct ciuki_device_record record;
    assert(ndis_installed_isa_record(0,&record) && record.bus==NDP_DEVICE_NONPCI && !ndis_installed_isa_record(1,&record));
    struct ndp_device key={record.bus,record.slot,record.function,record.vendor,record.device,record.sub_vendor,record.sub_device,record.revision};
    bool busy=true;assert(ndis_installed_nonpci(&key,&busy) && !busy);
    key.slot=NDIS_ISA_ACPI;assert(!ndis_installed_nonpci(&key,&busy) && busy);
    struct kmod_device control;
    assert(!ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE,&control) && control.kind==KMOD_DEVICE_CM &&
        control.bus==0 && control.dev==NDIS_ISA_ROOT && control.fn==7 && r34_pins==1);
    assert(ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+1,&control)==-ENODEV);
    key.slot=NDIS_ISA_ROOT;
    assert(ndis_installed_nonpci_stop(&key)==1 && ndis_installed_nonpci_stop(NULL)==-EINVAL);
    static struct installed saved_card;saved_card=card;
    memset(&card,0,sizeof(card));installed[0]=&card;
    card.native.nonpci=true;card.native.isa_id=r34_node.id;
    card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_STARTING;
    assert(ndis_installed_nonpci(&key,&busy) && busy);
    card.control_busy=true;assert(ndis_installed_nonpci_stop(&key)==-EBUSY);card.control_busy=false;
    unsigned stops=host_stops;
    assert(!ndis_installed_nonpci_stop(&key) && host_stops==stops+1 && card.activation.state==NDIS_ACT_SKIPPED);
    assert(ndis_installed_nonpci(&key,&busy) && !busy && ndis_installed_nonpci_stop(&key)==1);
    card=saved_card;
    memcpy(installed,was,sizeof(was));r34_isa_nodes=0;
    puts("PASS round 34 ISA Device Manager identity, missing-driver row, kmod worker key and DelService stop");
}
#include "tests/host/ndis/r34_isa_lifecycle.inc"
static void raw_protocol_ready(void)
{
    static struct installed s;
    memset(&s,0,sizeof(s));s.native.fullmac=(struct ndis_fullmac_native *)(uintptr_t)1;s.native.miniport.medium=1;
    s.activation.state=NDIS_ACT_TESTING;assert(protocol_work_ready(&s));
    s.activation.state=NDIS_ACT_READY;assert(protocol_work_ready(&s));
    s.activation.state=NDIS_ACT_DISABLED;assert(!protocol_work_ready(&s));
    s.activation.state=NDIS_ACT_STARTING;assert(!protocol_work_ready(&s));
    s.activation.state=NDIS_ACT_TESTING;s.native.miniport.medium=0;assert(!protocol_work_ready(&s));
    s.native.fullmac=0;s.native.miniport.medium=NDIS_MEDIUM_IRDA;assert(!protocol_work_ready(&s));
    s.activation.state=NDIS_ACT_READY;assert(protocol_work_ready(&s));
    puts("PASS raw full-MAC protocols bind before packet admission; stopped and Ethernet adapters retain their admission rules");
}
static void round34_cardbus_retirement(void)
{
    struct installed saved=card;struct installed *slots[NDIS_HOST_MAX];memcpy(slots,installed,sizeof(slots));
    memset(installed,0,sizeof(installed));installed[0]=&card;
    card.pci=(struct pci_func){.bus=2,.dev=3,.vendor=0x8086,.device=0x100e};
    card.native.nonpci=false;card.native.netif=NULL;card.native.host.state=NDIS_HOST_LIVE;
    card.native.miniport.state=NDIS_MP_RUNNING;card.control_busy=false;card.leader=NULL;card.team_count=0;
    card.pci_absent=card.pci_restart=false;card.activation.state=NDIS_ACT_TESTING;card.activation.attempt=false;
    pci_clean_retirement=true;unsigned h=halts,u=unloads;
    ndis_installed_removed(&card.pci);
    assert(card.pci_absent && !card.pci_restart && card.native.host.state==NDIS_HOST_STOPPED);
    assert(halts==h+1 && unloads==u+1 && !strcmp(card.reason,"removed"));
    ndis_installed_removed(&card.pci);assert(halts==h+1 && unloads==u+1);
    struct netif row={.driver_context=&card.native,.generation=7};
    card.native.netif=&row;card.native.host.retired_generation=7;
    netif_retire_busy=true;assert(!retire_netif(&card) && card.native.netif==&row && !row.vacant);
    netif_retire_busy=false;card.native.retained=true;assert(!retire_netif(&card));card.native.retained=false;
    assert(retire_netif(&card) && !card.native.netif && row.vacant && !row.driver_context);
    struct pci_func other=card.pci;other.dev++;
    ndis_installed_arrived(&other);assert(card.pci_absent && !card.pci_restart);
    ndis_installed_arrived(&card.pci);assert(!card.pci_absent && card.pci_restart);
    /* A real fault remains retained and cannot be revived by arrival. */
    card.pci_absent=true;card.pci_restart=false;card.native.retained=true;
    card.native.host.state=NDIS_HOST_QUARANTINED;
    ndis_installed_arrived(&card.pci);assert(!card.pci_absent && !card.pci_restart && card.native.retained);
    /* A group retains its member/package mapping across a busy settings
     * store; only the completed persistence permits peers to restart. */
    static struct installed peer;memset(&peer,0,sizeof(peer));peer.leader=&card;
    card.native.retained=false;card.native.host.state=NDIS_HOST_STOPPED;
    card.team_count=1;card.team[0]=&peer;card.native.config_member_sequence[0]=2;
    card.native.config_member_persisted[0]=1;
    assert(!retire_team(&card) && card.team_retire_pending && peer.leader==&card && card.team_count==1);
    peer.pci=other;peer.pci_absent=true;
    installed[1]=&peer;
    ndis_installed_arrived(&peer.pci);
    assert(!peer.pci_absent && peer.pci_restart && peer.leader==&card);
    card.native.config_sequence=card.native.config_persisted;
    card.native.config_bus_sequence=card.native.config_bus_persisted;
    for(unsigned c=0;c<card.component_count;c++) card.native.config_component_sequence[c]=card.native.config_component_persisted[c];
    card.native.config_member_persisted[0]=2;
    assert(retire_team(&card) && !card.team_retire_pending && !card.team_count && !peer.leader && peer.pci_restart);
    pci_clean_retirement=false;card=saved;memcpy(installed,slots,sizeof(slots));
    puts("PASS round 34 installed CardBus removal: Halt then Unload, stopped insertion retired once, explicit arrival enables reuse, retained fault not revived");
}
static unsigned card_remove_calls,card_remove_pending,card_remove_halts;
static int card_remove_error;
static bool card_remove_fault;
static int card_remove_notification(void *ctx,uint32_t generation)
{
    assert(ctx==&card && generation==7 && card.control_busy && halts==card_remove_halts);
    card_remove_calls++;
    if(card_remove_fault) card.native.host.state=NDIS_HOST_QUARANTINED;
    if(card_remove_pending) { card_remove_pending--;return -EAGAIN; }
    return card_remove_error;
}
static void round34_card_notifications(void)
{
    struct installed saved=card;
    struct ndis_vxd_provider provider={.context=&card,.generation=7,.remove=card_remove_notification};
    memset(&card,0,sizeof(card));card.native.memory.vxd_provider=&provider;
    card.native.host.state=NDIS_HOST_LIVE;card.native.host.generation=7;
    card.native.miniport.state=NDIS_MP_RUNNING;card.activation.state=NDIS_ACT_TESTING;
    pci_clean_retirement=true;card_remove_halts=halts;card_remove_pending=3;
    assert(!service_stop_one(&card) && card_remove_calls==4 && halts==card_remove_halts+1);
    assert(card.native.host.state==NDIS_HOST_STOPPED && !card.control_busy);
    /* A notification allocation failure cannot fall through to Halt. */
    card.native.host.state=NDIS_HOST_LIVE;card.native.miniport.state=NDIS_MP_RUNNING;
    card.activation.state=NDIS_ACT_TESTING;card_remove_error=-ENOMEM;card_remove_halts=halts;
    assert(service_stop_one(&card)==-ENOMEM && card.activation.state==NDIS_ACT_FAILED && !card.control_busy && halts==card_remove_halts);
    card_remove_error=0;card.activation.state=NDIS_ACT_TESTING;provider.generation=8;
    unsigned calls=card_remove_calls;
    assert(service_stop_one(&card)==-EIO && card_remove_calls==calls && halts==card_remove_halts);
    provider.generation=7;card.native.host.state=NDIS_HOST_LIVE;card.activation.state=NDIS_ACT_TESTING;
    card_remove_fault=true;card_remove_pending=1;
    assert(service_stop_one(&card)==-EIO && halts==card_remove_halts && !card.control_busy);
    card_remove_fault=false;pci_clean_retirement=false;card=saved;
    puts("PASS installed Card Services Stop: removal callbacks return before Halt/Unload, queue retries, allocation/generation/fault failures contained");
}
#include "tests/host/ndis/r34_pccard_installed.inc"
int main(void)
{
    /* fx-ndis round 14/15: the host's package is a v9 record of its own
     * length (with_value rebuilds it). */
    card.package=calloc(1,sizeof(*card.package));assert(card.package);
    card.package->version=NDP_VERSION;card.package->size=sizeof(*card.package);
    names();persistence();devices();controls();service_stop();dll_initialize();round27_children();round32_children_tree();round28_child_removed();round28_config();round30_protocol();round31_protocols();round32_hot_binding();round32_teams();round33c_teams();round33c_prepare();round33_release();
    round34_release_snapshot();
    round34_isa_inventory();
    round34_firmware_lifecycle();
    raw_protocol_ready();
    round34_cardbus_retirement();
    round34_card_notifications();
    round34_pccard_installed();
    round33b_installed();round33b_installed_net();                       /* fx-ndis round 33 (agent B) */
    struct ndp_manifest *own=card.package;round26_bus();card.package=own;free(card.package);
    puts("PASS installed NDIS: INF friendly name, durable fault retry, skipped Device Manager state, update ownership, completed Disable/Enable and timeout, "
         "service stop (netif, halt then the round 25 unload, unload past the halt deadline, unload hang, initializing, busy, halt timeout, unproved idle)");
}
