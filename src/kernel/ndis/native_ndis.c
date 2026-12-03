/* Native glue for the NDIS scalar upper edge. Foreign callbacks use the
 * existing process dispatcher exclusively. SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "execution.h"
#include "package.h"
#include "config_store.h"
#include "bus.h"
#include "upper.h"
#include "pccard.h"
#pragma weak ndis_pccard_attribute
#include <ciuki/sha256.h>
#include <ciuki/kernel.h>
#include <ciuki/net.h>
#include <ciuki/desktop.h>
#include "../../../sdk/private/ndis_names.h"
extern int entropy_get(void *,size_t) __attribute__((weak));
static int queue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ return ndis_native_enqueue(ctx,kind,fn,argc,args,ndis_execution_now(),token); }
/* The driver's INIT sections stay until the last adapter's
 * MiniportInitialize returned (fx-ndis round 32, teams: the members start
 * after the first adapter; round 6 lead decision: kept until
 * MiniportInitialize returns, then released as the loader discards them). */
static int adapter_result(struct ndis_native *n,struct ndis_miniport *m,uint32_t token,uint32_t *value);
static int result(void *ctx,uint32_t token,uint32_t *value)
{ struct ndis_native *n=ctx;return adapter_result(n,&n->miniport,token,value); }
static bool init_discard_due(struct ndis_native *n,const struct ndis_miniport *m)
{
    if(n->upper.live && ndis_upper_members_initializing(&n->upper)) {
        /* The first adapter returns before its members start; a member
         * returning is the last one when no other member still waits. */
        if(m==&n->miniport) return false;
        for(unsigned k=0;k<n->member_count;k++) {
            const struct ndis_miniport *x=ndis_upper_member(&n->upper,n->member[k].upper);
            if(x!=m && (!x || x->state==NDIS_MP_REGISTERED || x->state==NDIS_MP_INITIALIZING) &&
               !n->upper.member[n->member[k].upper].disabled) return false;
        }
    }
    return !n->host.image->init_discarded;
}
static int adapter_result(struct ndis_native *n,struct ndis_miniport *m,uint32_t token,uint32_t *value)
{
    bool initializing=m->state==NDIS_MP_INITIALIZING && token==m->lifecycle && init_discard_due(n,m);
    if(initializing && !ndis_native_init_hold(n,true)) return 0;
    if(!ndis_native_take_result(n,n->host.generation,token,value)) {
        if(initializing) (void)ndis_native_init_hold(n,false);
        return 0;
    }
    if(initializing) {
        bool discarded=ntimage_discard_init(n->host.image);
        /* Round 24: the export drivers' INIT sections go with the driver's. */
        for(unsigned i=0;discarded && i<n->module_count;i++)
            discarded=!n->modules[i] || n->modules[i]->image.init_discarded || ntimage_discard_init(&n->modules[i]->image);
        if(!discarded) {
            ndis_host_stop(&n->host,"ndis-init-discard",0,0,ndis_execution_now());*value=NDIS_FAILURE;
        }
        (void)ndis_native_init_hold(n,false);
    }
    return 1;
}
static int interrupt(void *ctx,bool install,uint32_t isr,uint32_t dpc)
{
    struct ndis_native *n=ctx;
    if(install) { n->adapter_context=n->miniport.context;return ndis_native_irq_bind(n,isr,dpc); }
    if(!n->hardware->mask(n,true) || n->isr_callback || n->dpc_callback || n->host.irq_pending) return 0;
    /* The native registry owns synchronization and pending accounting. A
     * routine still chained on the line (round 24) keeps it armed. */
    int ok=ndis_native_irq_unbind(n);
    if(n->irq_attached || n->isa_irq_attached) (void)n->hardware->mask(n,false);
    return ok;
}
static void link(void *ctx,bool carrier)
{
    struct ndis_native *n=ctx;
    if(n->netif) {
        n->netif->link=carrier?NET_LINK_UP:NET_LINK_DOWN;
        if(!carrier && n->netif->bridge_epoch!=UINT32_MAX) n->netif->bridge_epoch++;
    }
}
static void record(void *ctx,const char *phase)
{
    struct ndis_native *n=ctx;
    klog("[ndis] phase=%s driver=%s generation=%u",phase,n->host.image->file,n->memory.generation);
}
static struct ndis_native_member *current_member(struct ndis_native *);
/* fx-ndis round 32 (teams): the function of the adapter the current call
 * names (a member's, else the host's first adapter's). */
static const struct pci_func *current_function(struct ndis_native *n,const struct ndis_hardware **q)
{
    struct ndis_native_member *e=current_member(n);
    if(q) *q=e?e->hardware:n->hardware;
    return e?&e->pci:&n->pci;
}
/* A range is one of that function's BARs (a member cannot register the
 * first adapter's ranges, nor the reverse). */
static bool own_bar(struct ndis_native *n,uint32_t base,uint32_t bytes,bool io)
{
    if(n->nonpci) return ndis_native_isa_range(n,io?NDIS_CM_IO:NDIS_CM_MEM,base,bytes);
    if(!n->member_count) return true;                                   /* rounds 1-31: the host's ranges */
    const struct ndis_hardware *q;const struct pci_func *f=current_function(n,&q);
    for(unsigned b=0;b<6;b++) if(q->bar_bytes[b] && !!(f->bar[b]&1)==io && (f->bar[b]&(io?~3u:~15u))==base && q->bar_bytes[b]==bytes) return true;
    return false;
}
static unsigned pci(void *ctx,bool write,unsigned offset,void *data,unsigned bytes)
{
    struct ndis_native *n=ctx;if(n->nonpci) return 0;
    struct ndis_native_member *e=current_member(n);
    if(e) return ndis_native_member_pci(n,e,write,offset,data,bytes);
    return write?ndis_native_pci_write(ctx,offset,data,bytes):ndis_native_pci_read(ctx,offset,data,bytes);
}
static uint32_t ports(void *ctx,unsigned first,unsigned bytes,bool release)
{
    (void)release;struct ndis_native *n=ctx;
    if(!bytes || first>=65536 || bytes>65536-first || !own_bar(n,first,bytes,true)) return 0;
    for(unsigned i=0;i<n->host.port_count;i++) if(first>=n->host.ports[i].first && first+bytes<=n->host.ports[i].end) return first;
    return 0;
}
static uint32_t mmio(void *ctx,uint32_t address,unsigned bytes,bool release)
{
    struct ndis_native *n=ctx;
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        struct ndis_host_map *p=&n->host.mappings[i];
        if(p->kind!=NDIS_HOST_BAR || !p->live || !bytes || bytes!=p->bytes || !own_bar(n,p->physical,p->bytes,false)) continue;
        if(!release && address==p->physical) return p->va;
        if(release && address==p->va) {
            if(ndis_user_mapping_apply(&n->memory,p,false)) return 0;
            p->live=false;return address;
        }
    }
    return 0;
}
static unsigned resources(void *ctx,void *out,unsigned capacity)
{
    struct ndis_native *n=ctx;
    if(n->nonpci) { uint32_t bytes=0;return ndis_cm_partial_list(&n->isa,out,capacity,&bytes)?bytes:0; }
    uint8_t list[128]={1,0,1,0};unsigned count=0;
    const struct ndis_hardware *q;const struct pci_func *f=current_function(n,&q);   /* round 32: the named adapter's */
    for(unsigned i=0;i<6;i++) {
        uint32_t bytes=q->bar_bytes[i];if(!bytes) continue;
        uint8_t *p=list+8+count*16;
        if(count==7) return 0;
        bool io=!!(f->bar[i]&1);p[0]=io?1:3;p[1]=1;pe_put16(p+2,io?1:0);
        pe_put32(p+4,f->bar[i]&(io?~3u:~15u));pe_put32(p+12,bytes);count++;
    }
    if(count==7 || !f->irq_line) return 0;
    uint8_t *p=list+8+count*16;p[0]=2;p[1]=3;
    pe_put32(p+4,f->irq_line);pe_put32(p+8,f->irq_line);pe_put32(p+12,1);count++;
    pe_put32(list+4,count);unsigned bytes=8+count*16;
    if(capacity<bytes) return 0;memcpy(out,list,bytes);return bytes;
}
static void log_event(void *ctx,uint32_t code,const uint32_t *data,unsigned count)
{ (void)ctx;klog("[ndis] event=%x words=%u first=%x",code,count,count?data[0]:0); }
static void refuse_device(void *ctx,const char *driver)
{ (void)ctx;klog("[ndis] control-device refused driver=%s",driver); }
static int driver_file(void *ctx,const char *name,uint32_t offset,void *out,uint32_t bytes,uint32_t *size)
{
    struct ndis_native *n=ctx;
    /* Round 33 (decision 4a): a team member's NdisOpenFile reads its own
     * package's files first (its driver's firmware), then the host's. */
    const struct ndis_native_member *e=current_member(n);
    if(e && e->parameters && e->parameters!=n->ndis.parameters) {
        const int r=ndis_package_driver_file(e->parameters,name,offset,out,bytes,size);
        if(r!=-ENOENT) return r;
    }
    return n->ndis.parameters?ndis_package_driver_file(n->ndis.parameters,name,offset,out,bytes,size):-ENOENT;
}
/* fx-ndis round 20: NdisWriteConfiguration's values, kernel-owned (the
 * driver cannot reach them), read before the installed package's. Each is a
 * registry value: at most NDP_VALUE_MAX bytes. The total is bounded
 * (config_store.h NDIS_CONFIG_WRITE_LIMIT) so a driver writing names in a
 * loop cannot exhaust kernel memory; past it a write returns
 * NDIS_STATUS_RESOURCES. Round 21 (lead decision 1): every successful write
 * advances config_sequence; the installed worker makes the set durable in
 * the package's sealed SYSTEM-store record, read back at the next host start
 * (ndis_native_config_restore), as Windows' registry keeps the value. */
struct ndis_config_write { struct ndis_config_write *next;uint32_t size,type,bytes;bool transient;
                           char key[NDIS_CONFIG_KEY],name[NDIS_CONFIG_NAME];uint8_t data[]; };
/* fx-ndis round 24 (lead decision 1): keys ZwCreateKey created with
 * REG_OPTION_VOLATILE, kept for the boot (across host restarts) as Windows
 * keeps volatile keys in memory until shutdown. A value whose key is one of
 * them or lies below one is transient: readable this boot, never in the
 * sealed record, so the next boot starts without it (ReactOS 0.4.15
 * ntoskrnl/config/cmparse.c CmpDoCreateChild: Volatile storage). */
struct ndis_config_volatile { struct ndis_config_volatile *next;uint32_t size;char key[NDIS_CONFIG_KEY]; };
static bool volatile_under(const char *key,const char *base)
{
    size_t n=strlen(base),k=strlen(key);char head[NDIS_CONFIG_KEY];
    if(k<n || (k>n && key[n]!='\\' && (!n || base[n-1]!='/')) || n>=sizeof(head)) return false; /* "service/": the root */
    memcpy(head,key,n);head[n]=0;return ciuki_ndis_ansi_compare(head,base,0);
}
static bool key_transient(const struct ndis_native *n,const char *key)
{
    for(const struct ndis_config_volatile *v=n->config_volatile;v;v=v->next) if(volatile_under(key,v->key)) return true;
    return false;
}
int ndis_native_config_key(void *ctx,const char *key,unsigned op)
{
    struct ndis_native *n=ctx;
    if(strlen(key)>=NDIS_CONFIG_KEY) return 0;
    if(op==NDIS_CONFIG_KEY_TRANSIENT) return key_transient(n,key);
    if(op==NDIS_CONFIG_KEY_EXISTS) {
        for(const struct ndis_config_volatile *v=n->config_volatile;v;v=v->next) if(volatile_under(v->key,key)) return 1;
        return 0;
    }
    if(op!=NDIS_CONFIG_KEY_MARK) return 0;
    if(key_transient(n,key)) return 1;
    uint32_t size=(uint32_t)sizeof(struct ndis_config_volatile);
    if(n->config_write_bytes>NDIS_CONFIG_WRITE_LIMIT-size) return 0;
    struct ndis_config_volatile *v=desktop_buffer_alloc(size,MM_NET);
    if(!v) return 0;
    memset(v,0,sizeof(*v));v->size=size;memcpy(v->key,key,strlen(key)+1);
    v->next=n->config_volatile;n->config_volatile=v;n->config_write_bytes+=size;return 1;
}
/* fx-ndis round 31: the component a written key belongs to ("#<c>/..."), or -1. */
static int config_component(const char *key)
{ return key[0]=='#' && key[1]>='0' && key[1]<(char)('0'+NDIS_BIND_PROTOCOLS) && key[2]=='/'?key[1]-'0':-1; }
static bool config_same(const struct ndis_config_write *w,const char *key,const char *name)
{ return ciuki_ndis_ansi_compare(w->key,key,0) && ciuki_ndis_ansi_compare(w->name,name,0); }
/* fx-ndis round 33 (decision 4b): the team member whose instance tag
 * prefixes key ("@<bus>:<dev>.<fn>/..."), -1 for none; *skip the length of
 * the prefix with its slash. */
static int config_member(const struct ndis_native *n,const char *key,size_t *skip)
{
    if(key[0]!='@') return -1;
    for(unsigned k=0;k<n->member_count && k<NDIS_TEAM_MEMBERS-1;k++) {
        char tag[16];ndis_native_member_tag(&n->member[k].pci,tag);const size_t t=strlen(tag);
        if(!strncmp(key,tag,t) && key[t]=='/') { if(skip) *skip=t+1;return (int)k; }
    }
    return -1;
}
/* The record part a written key belongs to: a protocol's ("#<c>/"), the bus
 * driver's ("bus/"), a team member's ("@<tag>/", its own package's), else
 * the host package's (a tag of a function not in the host included). */
static unsigned config_part_of(const struct ndis_native *n,const char *key)
{
    const int c=config_component(key);
    if(c>=0) return NDIS_CONFIG_PART_COMPONENT((unsigned)c);
    if(!strncmp(key,"bus/",4)) return NDIS_CONFIG_PART_BUS;
    const int k=config_member(n,key,0);
    return k>=0?NDIS_CONFIG_PART_MEMBER((unsigned)k):NDIS_CONFIG_PART_OWN;
}
static uint32_t *config_part_sequence(struct ndis_native *n,unsigned part,bool persisted);
static uint32_t config_insert(struct ndis_native *n,const char *key,const char *name,uint32_t type,uint32_t bytes,
                              int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
static uint32_t config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                             int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{
    struct ndis_native *n=ctx;
    uint32_t status=config_insert(n,key,name,type,bytes,fill,fill_context);
    if(status==NDIS_SUCCESS && !key_transient(n,key))                   /* a volatile value needs no record */
        (*config_part_sequence(n,config_part_of(n,key),false))++;       /* rounds 28/31/33: the record it belongs to */
    return status;
}
static uint32_t config_insert(struct ndis_native *n,const char *key,const char *name,uint32_t type,uint32_t bytes,
                              int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{
    if(strlen(key)>=sizeof(((struct ndis_config_write *)0)->key) ||
       strlen(name)>=sizeof(((struct ndis_config_write *)0)->name)) return NDIS_FAILURE;
    if(bytes>NDP_VALUE_MAX) return NDIS_RESOURCES;
    struct ndis_config_write **at=&n->config_writes;
    while(*at && !config_same(*at,key,name)) at=&(*at)->next;
    uint32_t size=(uint32_t)sizeof(struct ndis_config_write)+bytes,released=*at?(*at)->size:0;
    if(n->config_write_bytes-released>NDIS_CONFIG_WRITE_LIMIT-size) return NDIS_RESOURCES;
    struct ndis_config_write *w=desktop_buffer_alloc(size,MM_NET);
    if(!w) return NDIS_RESOURCES;
    memset(w,0,sizeof(*w));w->size=size;w->type=type;w->bytes=bytes;w->transient=key_transient(n,key);
    memcpy(w->key,key,strlen(key)+1);memcpy(w->name,name,strlen(name)+1);
    if(!fill(fill_context,w->data,bytes) || !ndp_value_valid(type,w->data,bytes)) {
        desktop_buffer_free(w,size,MM_NET);return NDIS_FAILURE;
    }
    struct ndis_config_write *old=*at;
    w->next=old?old->next:0;*at=w;
    n->config_write_bytes=n->config_write_bytes-released+size;
    if(old) desktop_buffer_free(old,old->size,MM_NET);
    return NDIS_SUCCESS;
}
static int config_value(void *ctx,unsigned index,struct ndp_value_view *out)
{
    struct ndis_native *n=ctx;struct ndis_config_write *w=n->config_writes;
    while(w && index--) w=w->next;
    if(!w) return 0;
    *out=(struct ndp_value_view){w->key,w->name,w->type,w->bytes,w->data};return 1;
}
/* The sealed record's entries: the durable values only. Round 28: of one
 * part (the bus driver's "bus/" values re-keyed "service/" for its record). */
struct config_part { struct ndis_native *n;unsigned part;char key[NDIS_CONFIG_KEY]; };
static int config_next(void *ctx,unsigned index,struct ndis_config_entry *e)
{
    struct config_part *p=ctx;struct ndis_config_write *w=p->n->config_writes;
    for(;w;w=w->next) {
        if(w->transient) continue;
        if(config_part_of(p->n,w->key)==p->part && !index--) break;
    }
    if(!w) return 0;
    const char *key=w->key;
    if(p->part>=NDIS_CONFIG_PART_MEMBER(0)) {                           /* round 33: "<view>/<path>" in the member's own record */
        size_t skip=0;if(config_member(p->n,key,&skip)<0) return 0;
        key+=skip;
    } else if(p->part>=NDIS_CONFIG_PART_COMPONENT(0)) key+=3;           /* round 31: "<view>/<path>" in the protocol's record */
    if(p->part==NDIS_CONFIG_PART_BUS) {
        size_t n=strlen(w->key+4);
        if(8+n>=sizeof(p->key)) return 0;   /* store_key keeps both views within the service view's bound */
        memcpy(p->key,"service/",8);memcpy(p->key+8,w->key+4,n+1);key=p->key;
    }
    *e=(struct ndis_config_entry){key,w->name,w->type,w->bytes,w->data};return 1;
}
uint32_t ndis_native_config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                                  int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{ return config_write(ctx,key,name,type,bytes,fill,fill_context); }
int ndis_native_config_value(void *ctx,unsigned index,struct ndp_value_view *out) { return config_value(ctx,index,out); }
/* The sequence (persisted: the persisted one) of a record part. */
static uint32_t *config_part_sequence(struct ndis_native *n,unsigned part,bool persisted)
{
    if(part>=NDIS_CONFIG_PART_MEMBER(0))                               /* round 33 */
        return persisted?&n->config_member_persisted[part-NDIS_CONFIG_PART_MEMBER(0)]:&n->config_member_sequence[part-NDIS_CONFIG_PART_MEMBER(0)];
    if(part>=NDIS_CONFIG_PART_COMPONENT(0))
        return persisted?&n->config_component_persisted[part-NDIS_CONFIG_PART_COMPONENT(0)]:&n->config_component_sequence[part-NDIS_CONFIG_PART_COMPONENT(0)];
    if(part==NDIS_CONFIG_PART_BUS) return persisted?&n->config_bus_persisted:&n->config_bus_sequence;
    return persisted?&n->config_persisted:&n->config_sequence;
}
uint32_t ndis_native_config_part_sequence(struct ndis_native *n,unsigned part,bool persisted)
{ return n && part<NDIS_CONFIG_PARTS?*config_part_sequence(n,part,persisted):0; }
void ndis_native_config_part_persisted(struct ndis_native *n,unsigned part,uint32_t sequence)
{ if(n && part<NDIS_CONFIG_PARTS) *config_part_sequence(n,part,true)=sequence; }
int ndis_native_config_record_part(struct ndis_native *n,unsigned part,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes)
{
    if(!n || part>=NDIS_CONFIG_PARTS) return 0;
    struct config_part p={n,part,{0}};
    return ndis_config_encode(out,cap,*config_part_sequence(n,part,false),seal,config_next,&p,bytes);
}
int ndis_native_config_record(struct ndis_native *n,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes)
{ return ndis_native_config_record_part(n,NDIS_CONFIG_PART_OWN,seal,out,cap,bytes); }
struct config_restore { struct ndis_native *n;const uint8_t *data;unsigned part;bool migrated,moved,own_tag;uint32_t members; };
static bool config_separate_protocol(const struct ndis_native *n)
{ return n->ndis.component_count && n->ndis.component[0].protocol && n->ndis.component[0].protocol!=n->ndis.parameters; }
static int restore_fill(void *ctx,uint8_t *out,uint32_t bytes)
{ const struct config_restore *r=ctx;memcpy(out,r->data,bytes);return 1; }
static int restore_one(void *ctx,const struct ndis_config_entry *e)
{
    struct config_restore *r=ctx;const char *key=e->key;char bus[NDIS_CONFIG_KEY];
    if(r->part>=NDIS_CONFIG_PART_MEMBER(0)) {                          /* round 33: the member's own record, its tag here */
        char tag[16];ndis_native_member_tag(&r->n->member[r->part-NDIS_CONFIG_PART_MEMBER(0)].pci,tag);
        /* Every entry is kept (read by the member's view 5 when it is an
         * "adapter/" one, written back as it was otherwise). */
        const size_t t=strlen(tag),n=strlen(key);
        if(t+1+n>=sizeof(bus)) return 0;                               /* never within NDIS_CONFIG_KEY's bound */
        memcpy(bus,tag,t);bus[t]='/';memcpy(bus+t+1,key,n+1);key=bus;
    } else if(r->part==NDIS_CONFIG_PART_OWN && key[0]=='@') {
        /* Round 33 (decision 4b): a round-32 team record kept the members'
         * values in the host package's record. A present member's go to its
         * own record (classified by their tag); the host's own function's
         * become its unprefixed keys; any other tag stays as it is. */
        char own[16];ndis_native_member_tag(&r->n->pci,own);const size_t t=strlen(own);
        const int k=config_member(r->n,key,0);
        if(k>=0) r->members|=1u<<k;
        else if(!strncmp(key,own,t) && key[t]=='/' && strlen(key+t+1)<sizeof(bus)) {
            memcpy(bus,key+t+1,strlen(key+t+1)+1);key=bus;r->own_tag=true;
        }
    } else if(r->part==NDIS_CONFIG_PART_BUS) {                         /* round 28: "service/<path>" is "bus/<path>" here */
        if(strncmp(key,"service/",8)) return 1;
        size_t n=strlen(key+8);if(4+n>=sizeof(bus)) return 1;
        memcpy(bus,"bus/",4);memcpy(bus+4,key+8,n+1);key=bus;
    } else if(r->part>=NDIS_CONFIG_PART_COMPONENT(0)) {                 /* round 31: the protocol's own views, "#<c>/" here */
        if(strncmp(key,"binding/",8) && strncmp(key,"service/",8) && strncmp(key,NDP_VIEW_INSTANCE,9)) return 1;
        size_t n=strlen(key);if(3+n>=sizeof(bus)) return 1;
        bus[0]='#';bus[1]=(char)('0'+(r->part-NDIS_CONFIG_PART_COMPONENT(0)));bus[2]='/';memcpy(bus+3,key,n+1);key=bus;
    } else if(!strncmp(key,"protsvc/",8) || (!strncmp(key,"binding/",8) && config_separate_protocol(r->n))) {
        /* Round 31 (decision 5): a round-30 record kept a separate
         * protocol's written values in the adapter's record ("protsvc/" its
         * service key, "binding/" its per-binding keys); they move to that
         * protocol's own record (component 0, the only protocol then). */
        size_t n=strlen(key+8);if(3+8+n>=sizeof(bus)) return 1;
        memcpy(bus,"#0/",3);memcpy(bus+3,key[0]=='p'?"service/":"binding/",8);memcpy(bus+11,key+8,n+1);key=bus;r->moved=true;
    }
    struct ndis_config_write *w=r->n->config_writes;
    while(w && !config_same(w,key,e->name)) w=w->next;
    if(w) return 1; /* this boot's later write wins */
    r->data=e->data;
    if(config_insert(r->n,key,e->name,e->type,e->bytes,restore_fill,r)!=NDIS_SUCCESS) return 0;
    if(r->part==NDIS_CONFIG_PART_OWN && !strncmp(key,"bus/",4)) r->migrated=true;   /* a round-27 child record */
    return 1;
}
int ndis_native_config_restore_part(struct ndis_native *n,unsigned part,const uint8_t seal[32],const uint8_t *record,size_t bytes)
{
    uint32_t sequence=0;struct config_restore r={n,0,part,false,false,false,0};
    if(!n || part>=NDIS_CONFIG_PARTS || !ndis_config_decode(record,bytes,seal,&sequence,0,0)) return 0;
    if(part>=NDIS_CONFIG_PART_MEMBER(0) && part-NDIS_CONFIG_PART_MEMBER(0)>=n->member_count) return 0;   /* round 33: no such member */
    if(!ndis_config_decode(record,bytes,seal,&sequence,restore_one,&r)) return 0;
    uint32_t *current=config_part_sequence(n,part,false),*persisted=config_part_sequence(n,part,true);
    if(sequence>*current) *current=sequence;
    if(sequence>*persisted) *persisted=sequence;
    /* Round 31: moved values leave the adapter's record and enter the
     * protocol's at the next stores. */
    if(r.moved) {
        if(n->config_sequence==n->config_persisted) n->config_sequence++;
        if(n->config_component_sequence[0]==n->config_component_persisted[0]) n->config_component_sequence[0]++;
    }
    /* Round 28: "bus/" values read from a child record move to the bus
     * package's record at the next store. */
    if(r.migrated && n->config_bus_sequence==n->config_bus_persisted) n->config_bus_sequence++;
    /* Round 33 (decision 4b): moved members' values leave the host's
     * record and enter each member's own at the next stores; the host's own
     * function's tagged values are stored again unprefixed. */
    if((r.members || r.own_tag) && n->config_sequence==n->config_persisted) n->config_sequence++;
    for(unsigned k=0;k<NDIS_TEAM_MEMBERS-1;k++)
        if((r.members&(1u<<k)) && n->config_member_sequence[k]==n->config_member_persisted[k]) n->config_member_sequence[k]++;
    return 1;
}
int ndis_native_config_restore(struct ndis_native *n,const uint8_t seal[32],const uint8_t *record,size_t bytes)
{ return ndis_native_config_restore_part(n,NDIS_CONFIG_PART_OWN,seal,record,bytes); }
/* fx-ndis round 29: the binding engine's host operations. */
static int bind_read(void *ctx,uint32_t at,void *out,uint32_t bytes) { struct ndis_native *n=ctx;return n->nt.ops.read(n,at,out,bytes); }
static int bind_write(void *ctx,uint32_t at,const void *in,uint32_t bytes) { struct ndis_native *n=ctx;return n->nt.ops.write(n,at,in,bytes); }
static uint32_t bind_alloc(void *ctx,uint32_t bytes) { struct ndis_native *n=ctx;return ndis_nt_pool(&n->nt,0,bytes,0x444e4942u); }
static int bind_free(void *ctx,uint32_t at) { struct ndis_native *n=ctx;return ndis_nt_free(&n->nt,at); }
static uint64_t bind_now(void *ctx) { (void)ctx;return ndis_execution_now(); }
static bool bind_executable(void *ctx,uint32_t fn)
{
    struct ndis_native *n=ctx;
    if(n->host.image && ntimage_executable(n->host.image,fn)) return true;
    for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && n->modules[i]->image.loaded && ntimage_executable(&n->modules[i]->image,fn)) return true;
    return false;
}
static void bind_fault(void *ctx,const char *why) { struct ndis_native *n=ctx;ndis_mp_fault(&n->miniport,why); }
static void bind_record(void *ctx,const char *what) { record(ctx,what); }
/* Round 30: the adapters' lower edges are the host's miniports (upper.h). */
static uint32_t bind_send(void *ctx,unsigned a,uint32_t p) { struct ndis_native *n=ctx;return ndis_upper_send(&n->upper,a,p); }
static uint32_t bind_buffer(void *ctx,uint32_t buffer,uint32_t bytes)
{ return ndis_nt_mdl(&((struct ndis_native *)ctx)->nt,buffer,bytes); }
static int bind_buffer_free(void *ctx,uint32_t mdl)
{ return ndis_nt_free_mdl(&((struct ndis_native *)ctx)->nt,mdl); }
static uint32_t bind_request(void *ctx,unsigned a,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes,uint32_t *done,uint32_t *needed)
{ struct ndis_native *n=ctx;return ndis_upper_request(&n->upper,a,set,oid,buffer,bytes,done,needed); }
static uint32_t bind_reset(void *ctx,unsigned a) { struct ndis_native *n=ctx;return ndis_upper_reset(&n->upper,a); }
static void bind_returned(void *ctx,unsigned a,uint32_t p) { struct ndis_native *n=ctx;ndis_upper_returned(&n->upper,a,p); }
static int bind_instance_start(void *ctx,unsigned i,uint32_t chars,uint32_t bytes,uint32_t context)
{ struct ndis_native *n=ctx;return ndis_upper_instance_start(&n->upper,i,chars,bytes,context); }
static int bind_instance_halt(void *ctx,unsigned i) { struct ndis_native *n=ctx;return ndis_upper_instance_halt(&n->upper,i); }
/* A virtual miniport model is kernel memory of the network owner, at most
 * NDIS_BIND_INSTANCES per host for the boot. */
static void *upper_alloc(void *ctx,unsigned bytes)
{ (void)ctx;void *p=desktop_buffer_alloc(bytes,MM_NET);if(p) memset(p,0,bytes);return p; }
static void upper_free(void *ctx,void *p,unsigned bytes) { (void)ctx;desktop_buffer_free(p,bytes,MM_NET); }
/* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice's control device
 * in this host's NT services (nt_services.h). */
static uint32_t register_device(void *ctx,uint32_t driver,uint32_t name,uint32_t link,uint32_t majors,uint32_t *device,uint32_t *handle)
{
    struct ndis_native *n=ctx;
    uint32_t status=ndis_nt_control_register(&n->services,driver,name,link,majors,device,handle);
    klog("[ndis] %s: NdisMRegisterDevice %s (%x)",n->owner?n->owner:"ndis",status?"failed":"created",status);
    return status;
}
static uint32_t deregister_device(void *ctx,uint32_t handle)
{ struct ndis_native *n=ctx;return ndis_nt_control_deregister(&n->services,handle); }
/* ---- fx-ndis round 32 (teams): the members' miniport operations and the
 * hardware of the adapter a service call names (ndis_services_adapter). */
static struct ndis_native_member *member_of(struct ndis_native *n,const struct ndis_miniport *m)
{
    if(!m || !m->team_member) return 0;
    for(unsigned k=0;k<n->member_count;k++) if(ndis_upper_member(&n->upper,n->member[k].upper)==m) return &n->member[k];
    return 0;
}
static struct ndis_native_member *current_member(struct ndis_native *n) { return member_of(n,ndis_services_adapter(&n->ndis)); }
static int member_queue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ struct ndis_native_member *e=ctx;return queue(e->native,kind,fn,argc,args,token); }
static int member_result(void *ctx,uint32_t token,uint32_t *value)
{
    struct ndis_native_member *e=ctx;struct ndis_miniport *m=ndis_upper_member(&e->native->upper,e->upper);
    return m?adapter_result(e->native,m,token,value):ndis_native_take_result(e->native,e->native->host.generation,token,value);
}
static int member_interrupt(void *ctx,bool install,uint32_t isr,uint32_t dpc)
{
    struct ndis_native_member *e=ctx;struct ndis_miniport *m=ndis_upper_member(&e->native->upper,e->upper);
    return m && ndis_native_member_irq(e->native,e,install,isr,dpc,m->context);
}
static void member_link(void *ctx,bool carrier)
{
    struct ndis_native_member *e=ctx;struct ndis_miniport *m=ndis_upper_member(&e->native->upper,e->upper);
    if(m && m->netif) link(e->native,carrier);                         /* only the miniport feeding the netif */
}
static void member_record(void *ctx,const char *phase)
{
    struct ndis_native_member *e=ctx;
    klog("[ndis] phase=%s driver=%s member=%02x:%02x.%x",phase,e->native->host.image->file,e->pci.bus,e->pci.dev,e->pci.fn);
}
void ndis_native_adapter_name(const struct pci_func *p,char out[NDIS_BIND_NAME])
{
    /* name-based from the function's identity until the package record
     * carries the NetCfgInstanceId (ANS stage (b)); package.c
     * ndp_adapter_guid computes the same name (host test netcfg_ids). */
    char identity[64];uint8_t digest[32];
    ksnprintf(identity,sizeof(identity),"ciukios-netcfg:%02x:%02x.%x:%04x:%04x:%04x:%04x",p->bus,p->dev,
              p->fn,p->vendor,p->device,p->sub_vendor,p->sub_device);
    sha256(identity,strlen(identity),digest);ndis_upper_device_name(out,digest);
}
void ndis_native_device_name(const struct ndis_native *n,char out[NDIS_BIND_NAME])
{
    if(!n->nonpci) { ndis_native_adapter_name(&n->pci,out);return; }
    uint32_t key[8];char identity[96];uint8_t digest[32];
    if(!ndis_isa_device_key(&n->isa_id,key)) { out[0]=0;return; }
    ksnprintf(identity,sizeof(identity),"ciukios-netcfg:%03x:%02x.%04x:%04x:%04x:%04x:%04x",key[0],key[1],key[2],key[3],key[4],key[5],key[6]);
    sha256(identity,strlen(identity),digest);ndis_upper_device_name(out,digest);
}
int ndis_native_members_attach(struct ndis_native *n)
{
    if(!n || !n->upper.live) return 0;
    for(unsigned k=0;k<n->member_count;k++) {
        struct ndis_native_member *e=&n->member[k];char name[NDIS_BIND_NAME];
        ndis_native_adapter_name(&e->pci,name);
        struct ndis_mp_ops ops={e,member_queue,member_result,member_interrupt,member_link,member_record};
        int index=ndis_upper_member_add(&n->upper,&ops,name,e->pci.irq_line);
        if(index<0) return 0;
        e->upper=(unsigned)index;
        klog("[ndis] %s: team member %02x:%02x.%x joins the host as %s",n->owner?n->owner:"ndis",e->pci.bus,e->pci.dev,e->pci.fn,name);
    }
    return 1;
}
static uint32_t member_bus(void *ctx)
{ struct ndis_native *n=ctx;struct ndis_native_member *e=current_member(n);return e?e->pci.bus:n->pci.bus; }
/* Round 32 (agent H): a member's instance tag (ndis_services.h instance). */
static void member_instance(void *ctx,char out[16])
{
    struct ndis_native *n=ctx;struct ndis_native_member *e=current_member(n);
    out[0]=0;
    if(e) ndis_native_member_tag(&e->pci,out);
}
/* Round 32 (agent H): a member's own PCI PDO, answering for its function. */
static void member_pdo(void *ctx,uint32_t pdo)
{
    struct ndis_native *n=ctx;struct ndis_native_member *e=current_member(n);
    if(e && !ndis_nt_member_pdo(&n->services,pdo,(unsigned)(e-n->member),e->pci.bus,e->pci.dev,e->pci.fn))
        klog("[ndis] %s: member %02x:%02x.%x PDO not recorded",n->owner?n->owner:"ndis",e->pci.bus,e->pci.dev,e->pci.fn);
}
void ndis_native_member_tag(const struct pci_func *p,char out[16])
{ ksnprintf(out,16,"@%02x:%02x.%x",p->bus,p->dev,p->fn); }
/* fx-ndis round 33 (decision 4b): the package view 5 reads for the member
 * the current call names (ndis_services.h instance_package). */
static const struct ndp_manifest *member_package(void *ctx)
{ struct ndis_native *n=ctx;const struct ndis_native_member *e=current_member(n);return e?e->parameters:0; }
int ndis_native_member_package(struct ndis_native *n,unsigned k,const struct ndp_manifest *m,uint32_t instance_string)
{
    if(!n || k>=n->member_count || !n->upper.live || n->member[k].upper>=n->upper.member_count ||
       n->upper.member[n->member[k].upper].miniport) return 0;
    n->member[k].parameters=m;n->upper.member[n->member[k].upper].instance_string=instance_string;return 1;
}
/* fx-ndis round 33 (decision 4a): another miniport driver's registration
 * record (upper.h driver[]) takes DriverEntry's result as the host's own
 * calls do; it has no interrupt, link or channel of its own. */
static int driver_result(void *ctx,uint32_t token,uint32_t *value)
{ struct ndis_native *n=ctx;return ndis_native_take_result(n,n->host.generation,token,value); }
static int driver_interrupt(void *ctx,bool install,uint32_t isr,uint32_t dpc) { (void)ctx;(void)install;(void)isr;(void)dpc;return 0; }
static void driver_link(void *ctx,bool carrier) { (void)ctx;(void)carrier; }
static void driver_record(void *ctx,const char *phase)
{ struct ndis_native *n=ctx;klog("[ndis] %s: team member driver: %s",n->owner?n->owner:"ndis",phase); }
_Static_assert(NDIS_NT_MEMBER_SERVICES>=NDIS_UPPER_MEMBERS,"a service view per other driver");
int ndis_native_member_driver(struct ndis_native *n,unsigned k,uint32_t entry,uint32_t driver_object,uint32_t registry_path)
{
    if(!n || k>=n->member_count || !n->upper.live) return 0;
    const struct ndis_mp_ops ops={n,queue,driver_result,driver_interrupt,driver_link,driver_record};
    const int d=ndis_upper_driver_add(&n->upper,&ops,entry,driver_object,registry_path);
    if(d<0 || !ndis_upper_member_driver(&n->upper,n->member[k].upper,(unsigned)d)) return 0;
    /* Round 33 (lead, agent C): the driver's own service key in the NT
     * registry view (nt_services.h member_service), its values written into
     * this first member's own record ("@<tag>/service/"), as a host of that
     * device alone keeps its service key's values. */
    if(n->member[k].parameters && !n->services.member_service[d].parameters) {
        char tag[16];ndis_native_member_tag(&n->member[k].pci,tag);
        ksnprintf(n->services.member_service[d].prefix,sizeof(n->services.member_service[d].prefix),"%s/service/",tag);
        n->services.member_service[d].parameters=n->member[k].parameters;
    }
    return 1;
}
const char *ndis_native_member_problem(struct ndis_native *n,unsigned k)
{
    if(!n || k>=n->member_count || !n->upper.live || n->member[k].upper>=n->upper.member_count) return 0;
    const struct ndis_upper_member *e=&n->upper.member[n->member[k].upper];
    if(!e->driver_failed) return 0;
    /* A DriverEntry that returned success without NdisMRegisterMiniport
     * leaves no AddDevice for the device (Windows' CM_PROB_FAILED_ADD, 31);
     * a failure status is CM_PROB_FAILED_DRIVER_ENTRY (37). */
    const struct ndis_miniport *r=e->driver>=0 && (unsigned)e->driver<n->upper.driver_count?n->upper.driver[e->driver].registration:0;
    return r && r->entry_failed && !(r->entry_status&0x80000000u)?"team_member_add_device_failed":"team_member_driver_entry_failed";
}
/* fx-ndis round 33 (lead, agent C): a member driver whose DriverEntry
 * returned a failure status is unloaded as Windows unloads it: the I/O
 * manager makes its DRIVER_OBJECT temporary and drops its reference
 * (ReactOS 0.4.15 ntoskrnl/io/iomgr/driver.c IopInitializeDriverModule,
 * lines 646-651 and 685-692; no DriverUnload is called), and IopDeleteDriver
 * unloads the image at the object's last reference (line 104,
 * MmUnloadSystemImage). Here its image joins the held images (no routine
 * owed): it stays while device objects its DriverEntry created exist, and a
 * timer, DPC, work item or callback left in it stops the host at the release
 * (bug checks 0xC7/0xCE, contained). Its members keep their problem. */
static int held_add(struct ndis_native *,uint32_t driver,uint32_t unload,int module);
void ndis_native_member_drivers_poll(struct ndis_native *n)
{
    if(!n || !n->upper.live || !ndis_host_live(&n->host)) return;
    for(unsigned d=0;d<n->upper.driver_count;d++) {
        struct ndis_upper_driver *e=&n->upper.driver[d];const struct ndis_miniport *r=e->registration;
        if(!r || e->released || r->lifecycle || !r->entry_failed || !(r->entry_status&0x80000000u)) continue;
        e->released=true;
        int m=-1;
        for(unsigned i=0;i<n->module_count && m<0;i++) {
            const struct ndis_native_module *x=n->modules[i];
            if(x && x->image.loaded && e->entry>=x->image.pe.base && e->entry-x->image.pe.base<x->image.pe.size) m=(int)i;
        }
        if(m<0) continue;
        if(!held_add(n,e->driver_object,0,m)) {
            ndis_host_stop(&n->host,"member-driver-held-table",0,0,ndis_execution_now());return;
        }
        klog("[ndis] %s: team member driver's DriverEntry failed (%x); its image is unloaded",n->owner?n->owner:"ndis",
             r->entry_status);
    }
}
/* fx-ndis round 32 (agent G): sysdma_kernel.c; host fixtures have none
 * (NdisMRegisterDmaChannel then answers NDIS_STATUS_RESOURCES). */
extern void ndis_sysdma_kernel_ops(struct ndis_native *) __attribute__((weak));
int ndis_native_miniport_init(struct ndis_native *n)
{
    struct ndis_mp_ops ops={n,queue,result,interrupt,link,record};
    struct ndis_service_ops services={n,pci,ports,mmio,resources,log_event,refuse_device,driver_file,config_write,config_value,ndis_pccard_attribute,
                                      register_device,deregister_device,member_bus,member_instance,member_pdo,
                                      member_package};                   /* round 33 (decision 4b) */
    if(!ndis_mp_init(&n->miniport,&n->nt,&n->channel,&ops)) return 0;
    /* The package parameters become available after prepare on the initial
     * install; installed.c selects the class then as well. A restart may
     * already have the package here. Each transceiver has one IrLAP ID. */
    uint32_t irda_id=2166136261u;
    if(n->nonpci) {
        for(const char *p=n->isa_id.device_id;*p;p++) irda_id=(irda_id^(uint8_t)*p)*16777619u;
        for(const char *p=n->isa_id.instance;*p;p++) irda_id=(irda_id^(uint8_t)*p)*16777619u;
    }
    else irda_id^=(uint32_t)n->pci.bus<<16|(uint32_t)n->pci.dev<<8|n->pci.fn;
    uint32_t random_id=0;uint64_t boot_time=ndis_execution_now();
    if(entropy_get && !entropy_get(&random_id,sizeof(random_id))) irda_id=random_id;
    else irda_id^=(uint32_t)boot_time^(uint32_t)(boot_time>>32);
    ndis_irda_init(&n->irda,irda_id);
    n->irda.miniport=&n->miniport;
    if(n->services.parameters && !strncmp(n->services.parameters->class_name,NDP_IRDA_CLASS,sizeof(NDP_IRDA_CLASS)) &&
       !ndis_mp_medium(&n->miniport,NDIS_MEDIUM_IRDA)) return 0;
    n->miniport.raw_irq=n->pci.irq_line;
    n->miniport.isa_interrupt=n->nonpci;
    if(n->nonpci) for(unsigned i=0;i<n->isa.count;i++)
        if(n->isa.item[i].type==NDIS_CM_IRQ && n->isa.item[i].start==n->pci.irq_line)
            n->miniport.isa_latched=!(n->isa.item[i].flags&NDIS_CM_IRQ_LEVEL);
    if(!ndis_services_init(&n->ndis,&n->miniport,&services,n->runtime_base+256+NDIS_NT_EXPORTS*32)) return 0;
    n->ndis.bus_number=n->nonpci?0:n->pci.bus;
    if(n->nonpci) { n->ndis.isa=&n->isa;n->ndis.isa_pnp=n->isa_id.origin==NDIS_ISA_PNP;n->ndis.pcmcia=n->pccard!=NULL; }
    if(ndis_sysdma_kernel_ops) ndis_sysdma_kernel_ops(n);                  /* round 32 (agent G): system DMA (kernel only) */
    {
        const uint32_t veneers=n->runtime_base+256+NDIS_NT_EXPORTS*32;
        struct ndis_bind_ops b={n,bind_read,bind_write,bind_alloc,bind_free,bind_now,bind_executable,queue,result,bind_fault,
            bind_record,bind_send,bind_request,bind_reset,bind_returned,bind_instance_start,bind_instance_halt,
            veneers+NDIS_OP_CiukiOpenSend*32u,veneers+NDIS_OP_CiukiOpenSendPackets*32u,veneers+NDIS_OP_CiukiOpenTransferData*32u,
            veneers+NDIS_OP_CiukiOpenReset*32u,veneers+NDIS_OP_CiukiOpenRequest*32u};
        if(!ndis_bind_init(&n->binding,&b)) return 0;
        n->binding.buffers.context=n;n->binding.buffers.create=bind_buffer;n->binding.buffers.destroy=bind_buffer_free;
        n->ndis.binding=&n->binding;
        /* The physical adapter's name for protocols, "\Device\{GUID}":
         * name-based from the function's identity until the package record
         * carries the NetCfgInstanceId (ANS stage (b)). */
        char name[NDIS_BIND_NAME];ndis_native_device_name(n,name);
        /* Round 31: package.c ndp_adapter_guid computes the same name for
         * Device Manager's INetCfg (host test netcfg_ids). */
        struct ndis_upper_ops u={n,upper_alloc,upper_free};
        if(n->upper.live) ndis_upper_release(&n->upper);
        if(!ndis_upper_init(&n->upper,&n->binding,&n->ndis,&n->miniport,&ops,&u,name)) return 0;
        if(n->member_count && !ndis_native_members_attach(n)) return 0;     /* round 32: teams */
    }
    /* Stable, host-owned instance name; vendor installation parameters are
     * filled only by the selected f6-07 manifest, never pack-wide defaults. */
    uint16_t name[]={'C','i','u','k','i','O','S',' ','E','t','h','e','r','n','e','t',0};
    uint32_t at=ndis_nt_pool(&n->nt,0,8+sizeof(name),0x7369644e);
    struct ndis_nt_string str={sizeof(name)-2,sizeof(name),at+8};
    if(!at || !n->nt.ops.write(n,at,&str,8) || !n->nt.ops.write(n,at+8,name,sizeof(name))) return 0;
    n->ndis.instance_string=at;return ndis_native_fullmac_init(n);
}
int ndis_native_miniport_start(struct ndis_native *n,uint32_t driver,uint32_t path)
{
    if(!n || !ndis_host_live(&n->host) || !n->ndis.miniport) return 0;
    return n->fullmac?ndis_native_fullmac_start(n,driver,path):ndis_mp_start(&n->miniport,driver,path);
}
/* fx-ndis round 25: the orderly unload (native.h). */
enum { UNLOAD_IDLE,UNLOAD_HANDLER,UNLOAD_WALK,UNLOAD_DLL,UNLOAD_DONE,UNLOAD_BUS,UNLOAD_COMPONENTS,UNLOAD_COMPONENT,UNLOAD_PROTOCOL,UNLOAD_DRIVER };
/* fx-ndis round 32: the routine the I/O manager calls to unload component
 * k's driver: the NdisMRegisterUnloadHandler routine (ReactOS 0.4.15 ndis
 * miniport.c stores it as DriverObject->DriverUnload; Windows' NDIS calls
 * it from its own DriverUnload for a driver with a wrapper), else the
 * DriverUnload the driver stored in its DRIVER_OBJECT (+0x34, x86) itself,
 * as protocol drivers do in DriverEntry (the DDK's NDISUIO and passthru
 * samples); 0 when neither names the host's code. */
#define NT_DRIVER_UNLOAD 0x34u
static uint32_t component_unload_routine(struct ndis_native *n,const struct ndis_component *k)
{
    uint32_t routine=k->unload;
    if(!routine && k->driver && !n->nt.ops.read(n,k->driver+NT_DRIVER_UNLOAD,&routine,4)) routine=0;
    return routine && bind_executable(n,routine)?routine:0;
}
static bool unload_exported(void *ctx,unsigned m)
{ const struct ndis_native *n=ctx;return m<n->module_count && n->module_unload[m]; }
static int unload_call(struct ndis_native *n,uint32_t routine,unsigned argc,const uint32_t *args,uint64_t now,uint8_t phase)
{
    n->unload_routine=routine;
    if(!ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,argc,args,now,&n->unload_token)) {
        ndis_host_stop(&n->host,"driver-unload-queue",0,routine,now);return -EIO;
    }
    n->unload_due=now+NDIS_UNLOAD_BOUND_US;n->unload_phase=phase;return -EAGAIN;
}
int ndis_native_unload(struct ndis_native *n,uint64_t now)
{
    if(!n) return -EIO;
    if(n->unload_phase==UNLOAD_DONE) return 0;
    /* Round 27: below a running bus the miniport may never have been
     * initialized (no child package, a child problem, DriverEntry held). */
    const bool bus_idle=n->bus_host && (n->miniport.state==NDIS_MP_NEW || n->miniport.state==NDIS_MP_REGISTERED);
    if(!ndis_host_live(&n->host) || (n->miniport.state!=NDIS_MP_STOPPED && !bus_idle)) return -EIO;
    /* Round 32 (teams): the driver unloads after its last adapter halted. */
    if(n->unload_phase==UNLOAD_IDLE && !ndis_native_members_halted(n)) return -EAGAIN;
    /* Round 32: a component leaving the running host finishes first (its
     * own steps are bounded; the installed worker drives them). */
    if(n->hot.phase && n->unload_phase==UNLOAD_IDLE) return -EAGAIN;
    /* Round 32 (agent G): so does a held image's release (bounded). */
    if(ndis_native_held_busy(n) && n->unload_phase==UNLOAD_IDLE) return -EAGAIN;
    for(;;) switch(n->unload_phase) {
    case UNLOAD_IDLE:
        /* The driver unloads once its last device is gone: after its halt,
         * or below a bus after a successful DriverEntry whose device never
         * started (the I/O manager unloads a driver without devices: ReactOS
         * 0.4.15 io/iomgr/driver.c IopUnloadDriver). A failed DriverEntry
         * is never followed by an unload. */
        if(!n->miniport.halted && !(n->bus_host && n->miniport.entry_done)) { n->unload_phase=n->bus_host?UNLOAD_BUS:UNLOAD_DONE;break; }
        /* fx-ndis round 31: the component drivers above the adapter first
         * (the halt unbound them), each DriverUnload its NdisMRegister-
         * UnloadHandler named, called with its DRIVER_OBJECT as the I/O
         * manager calls DriverUnload (ReactOS 0.4.15 io/iomgr/driver.c
         * IopUnloadDriver; ndis miniport.c NdisMRegisterUnloadHandler stores
         * it as DriverObject->DriverUnload); only after a successful
         * DriverEntry; bounded as every unload step. */
        n->unload_component=0;n->unload_step=0;n->unload_waiting=false;n->unload_driver=0;n->unload_phase=UNLOAD_COMPONENTS;break;
    case UNLOAD_COMPONENTS: {
        /* Round 32 (lead decision 4): each driver of the host in turn, the
         * components first and the host's own image last; for each, the
         * ProtocolUnload of every protocol it still has registered (its
         * bindings went with the halt: "NDIS calls ProtocolUnload after
         * calling ProtocolUnbindAdapter once for each bound adapter",
         * Microsoft NDIS 5.1, binding.h), then its DriverUnload. */
        const unsigned components=n->ndis.component_count<NDIS_BIND_PROTOCOLS?n->ndis.component_count:NDIS_BIND_PROTOCOLS;
        bool next=false;
        while(!next && n->unload_component<=components) {
            const unsigned c=n->unload_component;const bool own=c==components;
            const struct ndis_component *k=own?0:&n->ndis.component[c];
            if(!own && !k->entered) { n->unload_component++;n->unload_step=0;continue; }
            if(!n->unload_step) {
                /* Its bindings go first (the halt queued their unbinds); a
                 * binding that does not go is a contained hang. */
                if(n->binding.live && !ndis_bind_owner_quiet(&n->binding,own?0u:c+1u)) {
                    if(!n->unload_waiting) { n->unload_waiting=true;n->unload_due=now+NDIS_BIND_PENDING_US+NDIS_BIND_CALL_US; }
                    if(now<n->unload_due) return -EAGAIN;
                    ndis_host_stop(&n->host,"component-unbind-hang",0,0,now);return -EIO;
                }
                n->unload_waiting=false;
                n->unload_count=(uint8_t)ndis_bind_owner_unloads(&n->binding,own?0u:c+1u,n->unload_list);n->unload_step=1;
            }
            if(n->unload_step<=n->unload_count) {
                const uint32_t routine=n->unload_list[n->unload_step++-1];
                if(bind_executable(n,routine)) return unload_call(n,routine,0,0,now,UNLOAD_PROTOCOL);
                continue;
            }
            n->unload_component++;n->unload_step=0;
            if(own) next=true;
            else {
                const uint32_t routine=k->driver?component_unload_routine(n,k):0;
                if(routine) { uint32_t object=k->driver;return unload_call(n,routine,1,&object,now,UNLOAD_COMPONENT); }
            }
        }
        /* Round 33 (decision 4a): the team members' other miniport drivers,
         * each unloaded once its adapters are halted (they halt before the
         * host's first adapter): its NdisMRegisterUnloadHandler routine with
         * its DRIVER_OBJECT, as the I/O manager calls a driver's DriverUnload
         * after its last device is removed (ReactOS 0.4.15
         * ntoskrnl/io/iomgr/driver.c IopUnloadDriver), before the host's own
         * driver; only after a successful DriverEntry. */
        while(n->upper.live && n->unload_driver<n->upper.driver_count) {
            const struct ndis_miniport *g=n->upper.driver[n->unload_driver++].registration;
            if(g && g->entry_done && g->unload && g->driver_object && bind_executable(n,g->unload)) {
                uint32_t object=g->driver_object;return unload_call(n,g->unload,1,&object,now,UNLOAD_DRIVER);
            }
        }
        if(n->miniport.unload && n->miniport.driver_object) {
            uint32_t object=n->miniport.driver_object;
            return unload_call(n,n->miniport.unload,1,&object,now,UNLOAD_HANDLER);
        }
        n->unload_phase=UNLOAD_WALK;break;
    }
    case UNLOAD_COMPONENT:
    case UNLOAD_PROTOCOL:
    case UNLOAD_DRIVER:
    case UNLOAD_HANDLER:
    case UNLOAD_DLL: {
        uint32_t status=0;
        if(!ndis_native_take_result(n,n->host.generation,n->unload_token,&status)) {
            if(now<n->unload_due) return -EAGAIN;
            ndis_host_stop(&n->host,n->unload_phase==UNLOAD_HANDLER?"driver-unload-hang":
                                    n->unload_phase==UNLOAD_COMPONENT?"component-unload-hang":
                                    n->unload_phase==UNLOAD_DRIVER?"member-driver-unload-hang":
                                    n->unload_phase==UNLOAD_PROTOCOL?"protocol-unload-hang":"dll-unload-hang",0,n->unload_routine,now);
            return -EIO;
        }
        if(n->unload_phase==UNLOAD_COMPONENT || n->unload_phase==UNLOAD_PROTOCOL || n->unload_phase==UNLOAD_DRIVER) {
            n->unload_phase=UNLOAD_COMPONENTS;break;
        }
        if(n->unload_phase==UNLOAD_DLL) {
            int m=n->unload_walk.pending;bool ok=!(status&0x80000000u);
            if(!ok && m>=0) klog("[ndis] %s: DllUnload failed (%x), kept loaded",n->modules[m]->name,status);
            if(!ndis_unload_walk_result(&n->unload_walk,ok)) { ndis_host_stop(&n->host,"dll-unload-walk",0,0,now);return -EIO; }
        }
        n->unload_phase=UNLOAD_WALK;break;
    }
    case UNLOAD_WALK: {
        int m=ndis_unload_walk_next(&n->unload_walk,unload_exported,n);
        if(m<0) { n->unload_phase=n->bus_host?UNLOAD_BUS:UNLOAD_DONE;break; }
        return unload_call(n,n->module_unload[m],0,0,now,UNLOAD_DLL);
    }
    case UNLOAD_DONE: return 0;
    case UNLOAD_BUS: {
        /* Round 26: the bus after the miniport (bus.h). */
        struct ndis_bus_host *b=n->bus_host;
        /* fx-ndis round 33 (agent B): a devnode's removal in place still in
         * progress ends first (each of its IRPs bounded as every bus call). */
        if(b->replacing) { const int r=ndis_bus_host_service(b,now);if(r==-EAGAIN) return -EAGAIN;if(r) return -EIO; }
        if(b->state==NDIS_BUS_HOST_READY || b->state==NDIS_BUS_HOST_PROBLEM || b->state==NDIS_BUS_HOST_ENUMERATED ||
           b->state==NDIS_BUS_HOST_ATTACHED || b->state==NDIS_BUS_HOST_CHILD_PROBLEM) {   /* round 27: a running bus without its child */
            if(!ndis_bus_host_remove(b)) { ndis_host_stop(&n->host,"bus-remove",0,0,now);return -EIO; }
        }
        if(b->state!=NDIS_BUS_HOST_REMOVING && b->state!=NDIS_BUS_HOST_UNLOADING && b->state!=NDIS_BUS_HOST_REMOVED) {
            n->unload_phase=UNLOAD_DONE;return 0;                          /* never enumerated, or failed already */
        }
        int r=ndis_bus_host_remove_poll(b,now);
        if(r==-EAGAIN) return -EAGAIN;
        if(r==-EIO) return -EIO;
        if(r==-EBUSY) klog("[ndis] %s: bus removal vetoed; the host stops with its devices",n->host.image?n->host.image->file:"bus");
        n->unload_phase=UNLOAD_DONE;return 0;
    }
    default: return -EIO;
    }
}
/* ---- fx-ndis round 32 (hot binding): one component leaves the running
 * host (native.h ndis_native_component_remove). ---- */
enum { HOT_IDLE,HOT_QUIET,HOT_PROTOCOL,HOT_DRIVER,HOT_DROP,HOT_WALK,HOT_IMAGES,HOT_CALL };
enum { HOT_KIND_PROTOCOL,HOT_KIND_DRIVER,HOT_KIND_DLL };
static int hot_call(struct ndis_native *n,uint32_t routine,unsigned argc,const uint32_t *args,uint64_t now,uint8_t kind)
{
    struct ndis_native_hot *h=&n->hot;
    h->routine=routine;
    if(!ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,argc,args,now,&h->token)) {
        ndis_host_stop(&n->host,"component-unload-queue",0,routine,now);h->phase=HOT_IDLE;return -EIO;
    }
    h->kind=kind;h->due=now+NDIS_UNLOAD_BOUND_US;h->phase=HOT_CALL;return -EAGAIN;
}
static int hot_stop(struct ndis_native *n,const char *why,uint32_t routine,uint64_t now)
{ ndis_host_stop(&n->host,why,0,routine,now);n->hot.phase=HOT_IDLE;return -EIO; }
/* ---- fx-ndis round 32 (agent G): images held by their device objects
 * (native.h ndis_native_held_poll). Sources: ReactOS 0.4.15
 * ntoskrnl/io/iomgr/device.c (IoCreateDevice references the DRIVER_OBJECT,
 * IopDeleteDevice dereferences it, IopUnloadDevice calls DriverUnload once
 * the last device goes), driver.c (IopUnloadDriver defers while a device is
 * referenced or attached; IopDeleteDriver -> MmUnloadSystemImage),
 * mm/ARM3/sysldr.c (MmUnloadSystemImage -> MiDereferenceImports); Microsoft
 * "Bug Check 0xC7 TIMER_OR_DPC_INVALID" and "Bug Check 0xCE
 * DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS". ---- */
static int held_find(const struct ndis_native *n,uint32_t driver)
{
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(n->held[i].live && driver && n->held[i].driver==driver) return (int)i;
    return -1;
}
/* The entry of driver (made if absent): module (>= 0) is its image's slot,
 * unload (non-zero) a DriverUnload still owed. 0 when the table is full. */
static int held_add(struct ndis_native *n,uint32_t driver,uint32_t unload,int module)
{
    int e=held_find(n,driver);
    if(e<0) {
        for(unsigned i=0;i<NDIS_BIND_PROTOCOLS && e<0;i++) if(!n->held[i].live) e=(int)i;
        if(e<0) return 0;
        n->held[e]=(struct ndis_native_held){.driver=driver,.module=-1,.live=true};
    }
    if(module>=0) n->held[e].module=(int8_t)module;
    if(unload) n->held[e].unload=unload;
    return 1;
}
bool ndis_native_held_busy(const struct ndis_native *n) { return n && n->held_release.phase!=0; }
/* fx-ndis round 33 (agent B, decision 3c): a child-bus driver retired from
 * its devnodes in place (bus.h ndis_bus_host_driver_remove) leaves as a held
 * component does (native.h ndis_native_driver_release). */
int ndis_native_driver_release(struct ndis_native *n,uint32_t driver,uint32_t unload,int module)
{ return n && driver && unload && held_add(n,driver,unload,module); }
int ndis_native_driver_held(struct ndis_native *n,uint32_t driver)
{
    const int e=n?held_find(n,driver):-1;
    if(e<0) return 0;
    if(n->held[e].unload || (n->held_release.phase && n->held_release.entry==(uint8_t)e)) return 1;
    return ndis_nt_driver_devices(&n->services,driver,false)?2:1;
}
/* Windows' unload-time check of an image's range (TIMER_OR_DPC_INVALID,
 * DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS), contained: 1 when
 * something still names module m's image and the host was stopped. */
static int pending_check(struct ndis_native *n,unsigned m,uint64_t now)
{
    const struct ndis_native_module *module=n->modules[m];const char *what=0;uint32_t at=0;
    const int kind=module->image.loaded?ndis_nt_pending_operations(&n->services,module->image.pe.base,module->image.pe.size,&what,&at):0;
    if(!kind) return 0;
    const bool timer=kind==1;
    klog("[ndis] %s: %s unloaded with a %s at %x still pending (Windows bug check 0x%s)",n->owner?n->owner:"ndis",
         module->name,what,at,timer?"C7":"CE");
    ndis_host_stop(&n->host,"driver-unloaded-pending-operations",0,at,now);
    n->hot.phase=HOT_IDLE;memset(&n->held_release,0,sizeof(n->held_release));
    return 1;
}
enum { HELD_IDLE,HELD_CALL,HELD_WALK,HELD_IMAGES };
enum { HELD_KIND_DRIVER=1,HELD_KIND_DLL };
static int held_stop(struct ndis_native *n,const char *why,uint32_t routine,uint64_t now)
{ ndis_host_stop(&n->host,why,0,routine,now);memset(&n->held_release,0,sizeof(n->held_release));return -EIO; }
static int held_call(struct ndis_native *n,uint32_t routine,unsigned argc,const uint32_t *args,uint64_t now,uint8_t kind)
{
    if(!ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,argc,args,now,&n->held_release.token))
        return held_stop(n,"held-unload-queue",routine,now);
    n->held_release.routine=routine;n->held_release.kind=kind;n->held_release.due=now+NDIS_UNLOAD_BOUND_US;
    n->held_release.phase=HELD_CALL;return -EAGAIN;
}
int ndis_native_held_poll(struct ndis_native *n,uint64_t now)
{
    if(!n) return -EIO;
    if(!ndis_host_live(&n->host)) { memset(&n->held_release,0,sizeof(n->held_release));return -EIO; }
    __typeof__(n->held_release) *r=&n->held_release;
    for(;;) switch(r->phase) {
    case HELD_IDLE: {
        /* One release at a time, never across a component removal's or the
         * driver's own unload walk. */
        if(n->hot.phase || n->unload_walk.started || n->unload_phase) return 0;
        for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) {
            struct ndis_native_held *e=&n->held[i];
            if(!e->live) continue;
            if(e->unload) {
                /* IopUnloadDevice: the deferred DriverUnload once no device
                 * of the driver is referenced or has a device attached. */
                if(ndis_nt_driver_devices(&n->services,e->driver,true)) continue;
                const uint32_t routine=e->unload,object=e->driver;e->unload=0;r->entry=(uint8_t)i;
                if(!bind_executable(n,routine)) continue;
                return held_call(n,routine,1,&object,now,HELD_KIND_DRIVER);
            }
            if(ndis_nt_driver_devices(&n->services,e->driver,false)) {
                if(!e->logged) {
                    e->logged=true;
                    klog("[ndis] %s: a driver image stays loaded while %u device object(s) of its driver exist",
                         n->owner?n->owner:"ndis",ndis_nt_driver_devices(&n->services,e->driver,false));
                }
                continue;
            }
            /* MmUnloadSystemImage: MiDereferenceImports from the image. */
            memset(r,0,sizeof(*r));r->entry=(uint8_t)i;r->phase=HELD_IMAGES;r->due=now+NDIS_UNLOAD_BOUND_US;
            const int m=e->module;
            if(m>=0 && (unsigned)m<n->module_count && n->modules[m] && (unsigned)m<n->unload_walk.count) {
                if(!ndis_unload_walk_from(&n->unload_walk,(unsigned)m)) return held_stop(n,"dll-unload-walk",0,now);
                r->phase=HELD_WALK;
            }
            break;
        }
        if(r->phase==HELD_IDLE) return 0;
        break;
    }
    case HELD_CALL: {
        uint32_t status=0;
        if(!ndis_native_take_result(n,n->host.generation,r->token,&status)) {
            if(now<r->due) return -EAGAIN;
            return held_stop(n,r->kind==HELD_KIND_DRIVER?"component-unload-hang":"dll-unload-hang",r->routine,now);
        }
        if(r->kind==HELD_KIND_DRIVER) { r->phase=HELD_IDLE;break; }
        const int m=n->unload_walk.pending;const bool ok=!(status&0x80000000u);
        if(!ok && m>=0 && n->modules[m]) klog("[ndis] %s: DllUnload failed (%x), kept loaded",n->modules[m]->name,status);
        if(!ndis_unload_walk_result(&n->unload_walk,ok)) return held_stop(n,"dll-unload-walk",0,now);
        if(ok && m>=0 && m<(int)NDIS_HOST_MODULES) r->walked[m]=true;
        r->phase=HELD_WALK;break;
    }
    case HELD_WALK: {
        const int m=ndis_unload_walk_next(&n->unload_walk,unload_exported,n);
        if(m<0) { r->phase=HELD_IMAGES;r->due=now+NDIS_UNLOAD_BOUND_US;break; }
        return held_call(n,n->module_unload[m],0,0,now,HELD_KIND_DLL);
    }
    case HELD_IMAGES: {
        struct ndis_native_held *e=&n->held[r->entry];const int own=e->module;
        for(int i=-1;i<(int)NDIS_HOST_MODULES;i++) {
            const int m=i<0?own:i;
            if(m<0 || (unsigned)m>=n->module_count || !n->modules[m] || (i>=0 && (!r->walked[i] || i==own))) continue;
            if(pending_check(n,(unsigned)m,now)) return -EIO;
            if(!ndis_native_module_unload(n,(unsigned)m)) {
                if(!ndis_native_quiescent(n) && now<r->due) return -EAGAIN;
                return held_stop(n,"component-image-unload",0,now);
            }
        }
        (void)ndis_nt_driver_forget(&n->services,e->driver);           /* IopDeleteDriver */
        klog("[ndis] %s: a held driver image was unloaded after its last device object",n->owner?n->owner:"ndis");
        memset(e,0,sizeof(*e));memset(r,0,sizeof(*r));
        return 0;
    }
    default: memset(r,0,sizeof(*r));return -EIO;
    }
}
int ndis_native_component_remove(struct ndis_native *n,unsigned c,uint64_t now)
{
    if(!n || c>=NDIS_BIND_PROTOCOLS || c>=n->ndis.component_count) return -EIO;
    struct ndis_native_hot *h=&n->hot;
    if(!ndis_host_live(&n->host)) { h->phase=HOT_IDLE;return -EIO; }
    if(h->phase!=HOT_IDLE && h->component!=c) return -EBUSY;
    struct ndis_component *k=&n->ndis.component[c];const unsigned owner=c+1u;
    for(;;) switch(h->phase) {
    case HOT_IDLE:
        if(ndis_native_held_busy(n)) return -EAGAIN;                     /* round 32 (agent G): a held image's release first */
        memset(h,0,sizeof(*h));h->component=(uint8_t)c;
        /* ProtocolUnbindAdapter for each binding, the virtual miniports
         * halted (a failure there is the engine's contained fault). */
        if(k->entered && !ndis_bind_owner_release(&n->binding,owner)) { h->phase=HOT_IDLE;return -EIO; }
        h->deadline=now+NDIS_BIND_PENDING_US+NDIS_BIND_CALL_US;h->phase=HOT_QUIET;break;
    case HOT_QUIET:
        if(!ndis_bind_owner_quiet(&n->binding,owner)) {
            if(!n->binding.live) { h->phase=HOT_IDLE;return -EIO; }
            if(now>=h->deadline) return hot_stop(n,"component-unbind-hang",0,now);
            return -EAGAIN;
        }
        h->count=k->entered?(uint8_t)ndis_bind_owner_unloads(&n->binding,owner,h->list):0;h->step=0;h->phase=HOT_PROTOCOL;break;
    case HOT_PROTOCOL:
        /* Decision 4: ProtocolUnload, after the unbinds, before DriverUnload. */
        if(h->step<h->count) {
            const uint32_t routine=h->list[h->step++];
            if(bind_executable(n,routine)) return hot_call(n,routine,0,0,now,HOT_KIND_PROTOCOL);
            break;
        }
        h->phase=HOT_DRIVER;break;
    case HOT_DRIVER: {
        h->phase=HOT_DROP;
        const uint32_t routine=k->entered && k->driver?component_unload_routine(n,k):0;
        /* Round 32 (agent G): ReactOS 0.4.15 io/iomgr/driver.c
         * IopUnloadDriver: while one of the driver's devices is referenced
         * or has a device attached it is not safe to unload; DriverUnload
         * is owed until none is (held_poll calls it then). */
        if(routine && ndis_nt_driver_devices(&n->services,k->driver,true)) {
            if(!held_add(n,k->driver,routine,-1)) return hot_stop(n,"component-held-table",0,now);
            klog("[ndis] %s: component %u's DriverUnload deferred: %u of its device object(s) referenced or attached",
                 n->owner?n->owner:"ndis",c,ndis_nt_driver_devices(&n->services,k->driver,true));
            break;
        }
        if(routine) { uint32_t object=k->driver;return hot_call(n,routine,1,&object,now,HOT_KIND_DRIVER); }
        break;
    }
    case HOT_CALL: {
        uint32_t status=0;
        if(!ndis_native_take_result(n,n->host.generation,h->token,&status)) {
            if(now<h->due) return -EAGAIN;
            return hot_stop(n,h->kind==HOT_KIND_PROTOCOL?"protocol-unload-hang":h->kind==HOT_KIND_DRIVER?"component-unload-hang":
                            "dll-unload-hang",h->routine,now);
        }
        if(h->kind==HOT_KIND_PROTOCOL) { h->phase=HOT_PROTOCOL;break; }
        if(h->kind==HOT_KIND_DRIVER) { h->phase=HOT_DROP;break; }
        const int m=n->unload_walk.pending;const bool ok=!(status&0x80000000u);
        if(!ok && m>=0 && n->modules[m]) klog("[ndis] %s: DllUnload failed (%x), kept loaded",n->modules[m]->name,status);
        if(!ndis_unload_walk_result(&n->unload_walk,ok)) return hot_stop(n,"dll-unload-walk",0,now);
        if(ok && m>=0 && m<(int)NDIS_HOST_MODULES) h->walked[m]=true;
        h->phase=HOT_WALK;break;
    }
    case HOT_DROP: {
        /* What the driver left registered goes with its code (binding.h
         * ndis_bind_owner_drop); then MiDereferenceImports from its image. */
        unsigned dropped=ndis_bind_owner_drop(&n->binding,owner);
        if(dropped) klog("[ndis] %s: component %u left %u registration(s) at its unload; dropped",n->owner?n->owner:"ndis",c,dropped);
        const int m=n->component_module[c];
        /* Round 32 (agent G): device objects of its driver remain: the
         * image stays (IopDeleteDriver unloads it at the driver object's
         * last reference); the component slot is free. */
        const unsigned devices=k->entered && k->driver?ndis_nt_driver_devices(&n->services,k->driver,false):0;
        if(devices || held_find(n,k->driver)>=0) {
            if(!held_add(n,k->driver,0,m)) return hot_stop(n,"component-held-table",0,now);
            klog("[ndis] %s: component %u left the running host; its image stays while %u device object(s) of its driver exist",
                 n->owner?n->owner:"ndis",c,devices);
            memset(k,0,sizeof(*k));n->component_module[c]=-1;memset(h,0,sizeof(*h));
            return 0;
        }
        h->phase=HOT_IMAGES;h->due=now+NDIS_UNLOAD_BOUND_US;
        if(m>=0 && (unsigned)m<n->module_count && n->modules[m] && (unsigned)m<n->unload_walk.count) {
            if(!ndis_unload_walk_from(&n->unload_walk,(unsigned)m)) return hot_stop(n,"dll-unload-walk",0,now);
            h->phase=HOT_WALK;
        }
        break;
    }
    case HOT_WALK: {
        const int m=ndis_unload_walk_next(&n->unload_walk,unload_exported,n);
        if(m<0) { h->phase=HOT_IMAGES;h->due=now+NDIS_UNLOAD_BOUND_US;break; }
        return hot_call(n,n->module_unload[m],0,0,now,HOT_KIND_DLL);
    }
    case HOT_IMAGES: {
        /* MmUnloadSystemImage: the component's image, then the export
         * drivers its walk unloaded; each between two host calls. */
        const int own=n->component_module[c];
        for(int i=-1;i<(int)NDIS_HOST_MODULES;i++) {
            const int m=i<0?own:i;
            if(m<0 || (unsigned)m>=n->module_count || !n->modules[m] || (i>=0 && (!h->walked[i] || i==own))) continue;
            if(pending_check(n,(unsigned)m,now)) return -EIO;              /* round 32 (agent G) */
            if(!ndis_native_module_unload(n,(unsigned)m)) {
                if(!ndis_native_quiescent(n) && now<h->due) return -EAGAIN;
                return hot_stop(n,"component-image-unload",0,now);
            }
        }
        if(k->driver) (void)ndis_nt_driver_forget(&n->services,k->driver);   /* round 32 (agent G): IopDeleteDriver */
        memset(k,0,sizeof(*k));n->component_module[c]=-1;
        memset(h,0,sizeof(*h));
        klog("[ndis] %s: component %u unloaded from the running host",n->owner?n->owner:"ndis",c);
        return 0;
    }
    default: h->phase=HOT_IDLE;return -EIO;
    }
}
void ndis_native_config_part_clear(struct ndis_native *n,unsigned part)
{
    if(!n || part<NDIS_CONFIG_PART_COMPONENT(0) || part>=NDIS_CONFIG_PART_MEMBER(0)) return;
    const int c=(int)(part-NDIS_CONFIG_PART_COMPONENT(0));
    for(struct ndis_config_write **at=&n->config_writes;*at;) {
        struct ndis_config_write *w=*at;
        if(config_component(w->key)!=c) { at=&w->next;continue; }
        *at=w->next;n->config_write_bytes-=w->size;desktop_buffer_free(w,w->size,MM_NET);
    }
    *config_part_sequence(n,part,false)=*config_part_sequence(n,part,true)=0;
}
/* Detach the stopped group's cache into the real per-instance record.
 * Nodes move without allocation; the existing per-instance budget still
 * applies. The group's most recent value replaces an older standalone
 * copy. Volatile metadata moves too, retaining Windows' boot lifetime. */
int ndis_native_config_member_split(struct ndis_native *n,unsigned k,struct ndis_native *to)
{
    if(!n || !to || n==to || k>=n->member_count || n->host.state!=NDIS_HOST_STOPPED ||
       n->task || to->task || n->retained || to->retained || n->memory.retained || to->memory.retained ||
       (to->host.state!=NDIS_HOST_NEW && to->host.state!=NDIS_HOST_STOPPED) ||
       n->config_member_sequence[k]!=n->config_member_persisted[k]) return 0;
    const struct pci_func *p=&n->member[k].pci,*q=&to->pci;
    if(n->nonpci || to->nonpci || p->bus!=q->bus || p->dev!=q->dev || p->fn!=q->fn ||
       p->vendor!=q->vendor || p->device!=q->device || p->sub_vendor!=q->sub_vendor ||
       p->sub_device!=q->sub_device || p->revision!=q->revision) return 0;
    uint64_t bytes=to->config_write_bytes;
    for(struct ndis_config_write *w=n->config_writes;w;w=w->next) {
        size_t skip=0;if(config_member(n,w->key,&skip)!=(int)k) continue;
        bytes+=w->size;
        for(struct ndis_config_write *old=to->config_writes;old;old=old->next)
            if(config_same(old,w->key+skip,w->name)) bytes-=old->size;
    }
    for(struct ndis_config_volatile *v=n->config_volatile;v;v=v->next) {
        size_t skip=0;if(config_member(n,v->key,&skip)!=(int)k) continue;
        bytes+=v->size;
        for(struct ndis_config_volatile *old=to->config_volatile;old;old=old->next)
            if(ciuki_ndis_ansi_compare(old->key,v->key+skip,0)) bytes-=old->size;
    }
    if(bytes>NDIS_CONFIG_WRITE_LIMIT) return 0;
    bool values=false;
    for(struct ndis_config_write **at=&n->config_writes;*at;) {
        struct ndis_config_write *w=*at;size_t skip=0;
        if(config_member(n,w->key,&skip)!=(int)k) { at=&w->next;continue; }
        for(struct ndis_config_write **old=&to->config_writes;*old;) {
            struct ndis_config_write *q=*old;
            if(!config_same(q,w->key+skip,w->name)) { old=&q->next;continue; }
            *old=q->next;to->config_write_bytes-=q->size;desktop_buffer_free(q,q->size,MM_NET);
        }
        *at=w->next;n->config_write_bytes-=w->size;
        memmove(w->key,w->key+skip,strlen(w->key+skip)+1);
        w->next=to->config_writes;to->config_writes=w;to->config_write_bytes+=w->size;values=true;
    }
    for(struct ndis_config_volatile **at=&n->config_volatile;*at;) {
        struct ndis_config_volatile *v=*at;size_t skip=0;
        if(config_member(n,v->key,&skip)!=(int)k) { at=&v->next;continue; }
        for(struct ndis_config_volatile **old=&to->config_volatile;*old;) {
            struct ndis_config_volatile *q=*old;
            if(!ciuki_ndis_ansi_compare(q->key,v->key+skip,0)) { old=&q->next;continue; }
            *old=q->next;to->config_write_bytes-=q->size;desktop_buffer_free(q,q->size,MM_NET);
        }
        *at=v->next;n->config_write_bytes-=v->size;
        memmove(v->key,v->key+skip,strlen(v->key+skip)+1);
        v->next=to->config_volatile;to->config_volatile=v;to->config_write_bytes+=v->size;
    }
    if(values) {
        if(n->config_member_sequence[k]>to->config_sequence) to->config_sequence=n->config_member_sequence[k];
        /* Re-store the merged standalone view. The member's last group
         * record is already durable; this also keeps older standalone
         * values that were never changed by the group. */
        if(to->config_sequence && to->config_persisted>=to->config_sequence) to->config_persisted=to->config_sequence-1;
    }
    n->config_member_sequence[k]=n->config_member_persisted[k]=0;
    return 1;
}
int ndis_native_config_forget(struct ndis_native *n)
{
    if(!n || n->host.state!=NDIS_HOST_STOPPED || n->task || n->retained || n->memory.retained) return 0;
    while(n->config_writes) {
        struct ndis_config_write *w=n->config_writes;n->config_writes=w->next;
        desktop_buffer_free(w,w->size,MM_NET);
    }
    while(n->config_volatile) {
        struct ndis_config_volatile *v=n->config_volatile;n->config_volatile=v->next;
        desktop_buffer_free(v,v->size,MM_NET);
    }
    n->config_write_bytes=0;n->config_sequence=n->config_persisted=0;
    n->config_bus_sequence=n->config_bus_persisted=0;
    memset(n->config_component_sequence,0,sizeof(n->config_component_sequence));
    memset(n->config_component_persisted,0,sizeof(n->config_component_persisted));
    memset(n->config_member_sequence,0,sizeof(n->config_member_sequence));
    memset(n->config_member_persisted,0,sizeof(n->config_member_persisted));
    return 1;
}
/* fx-ndis round 25: the bus-driver PnP model's host operations (native.h). */
static int bus_call(void *c,uint32_t routine,unsigned argc,const uint32_t *args,uint32_t *token)
{ struct ndis_native *n=c;return ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,argc,args,ndis_execution_now(),token); }
static int bus_result(void *c,uint32_t token,uint32_t *status)
{ struct ndis_native *n=c;return ndis_native_take_result(n,n->host.generation,token,status); }
static bool bus_live(void *c) { struct ndis_native *n=c;return ndis_host_live(&n->host); }
static void bus_stop(void *c,const char *why,uint32_t routine)
{ struct ndis_native *n=c;ndis_host_stop(&n->host,why,0,routine,ndis_execution_now()); }
static int bus_net_pnp(void *c,uint32_t device,bool cancel,uint32_t *status)
{
    struct ndis_native *n=c;const struct ndis_bus_host *h=n->bus_host;
    *status=0;
    if(!h || h->child>=h->bus.children || h->bus.child[h->child].pdo!=device || !n->binding.adapter[0].live) return 1;
    uint32_t result=0;
    int r=ndis_bind_pnp_step(&n->binding,0,cancel?NDIS_NET_EVENT_CANCEL_REMOVE:NDIS_NET_EVENT_QUERY_REMOVE,&result);
    if(r==1 && !cancel && result!=NDIS_BIND_SUCCESS) *status=0xc0000001u;
    return r;
}
void ndis_native_bus_ops(struct ndis_native *n,struct ndis_bus_ops *ops)
{ if(ops) *ops=(struct ndis_bus_ops){n,bus_call,bus_result,bus_live,bus_stop,upper_alloc,upper_free,bus_net_pnp}; }
