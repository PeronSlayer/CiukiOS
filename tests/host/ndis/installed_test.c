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
/* fx-ndis round 27: cpu.h is excluded; the children query's interrupt bracket. */
static unsigned irq_brackets;
static inline uint32_t irq_save(void) { irq_brackets++;return 0; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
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
uint32_t ntimage_dll_initialize(const struct ntimage *d)
{ return d==&modules_r24[0].image?0x401000u:d==&modules_r24[1].image?0x501000u:0; }
int ndis_native_enqueue(struct ndis_native *n,enum ndis_host_kind kind,uint32_t address,unsigned argc,const uint32_t *args,uint64_t now,uint32_t *token)
{ (void)now;assert(n==&card.native && kind==NDIS_HOST_LIFECYCLE && argc==1);dll_routines[dll_calls]=address;dll_paths[dll_calls]=args[0];*token=++dll_calls;return 1; }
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
    *out=r26_package(kind,r26_found[kind]->hardware_id);snprintf(path,240,"/System/drivers/k%u/x.sys",(unsigned)kind);return 1;
}
int ndis_package_find(const struct pci_func *p,struct ndp_manifest **out,char path[240]) { return ndis_package_find_kind(p,NDP_KIND_MINIPORT,out,path); }
void ndis_package_release(struct ndp_manifest *m) { free(m); }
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
{ assert(n==&card.native);r26_starts++;r26_start_args[0]=driver;r26_start_args[1]=path;return 1; }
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
    /* Both kinds on one function: contradictory, neither starts. */
    unsigned before=logs;struct ndp_manifest *kept_bus=s->bus_package,*kept=s->package;s->package=0;
    assert(!lookup(s,&ethernet) && !s->package && logs==before+1);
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
    free(host);free(bus);free(net);
    puts("PASS round 27 bus children: the function a System device named by its bus INF, children with code 28 until a "
         "driver is installed, UTF-8 device texts, PnP flags, the bound child package and its problem, a bus problem, "
         "the orderly stop (Disable) of a bus running alone and its unload hang");
}
int main(void)
{
    /* fx-ndis round 14/15: the host's package is a v9 record of its own
     * length (with_value rebuilds it). */
    card.package=calloc(1,sizeof(*card.package));assert(card.package);
    card.package->version=NDP_VERSION;card.package->size=sizeof(*card.package);
    names();persistence();devices();controls();service_stop();dll_initialize();round27_children();
    struct ndp_manifest *own=card.package;round26_bus();card.package=own;free(card.package);
    puts("PASS installed NDIS: INF friendly name, durable fault retry, skipped Device Manager state, update ownership, completed Disable/Enable and timeout, "
         "service stop (netif, halt then the round 25 unload, unload past the halt deadline, unload hang, initializing, busy, halt timeout, unproved idle)");
}
