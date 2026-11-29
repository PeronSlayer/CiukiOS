/* Native glue for the NDIS scalar upper edge. Foreign callbacks use the
 * existing process dispatcher exclusively. SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "execution.h"
#include "package.h"
#include "config_store.h"
#include "bus.h"
#include "upper.h"
#include <ciuki/sha256.h>
#include <ciuki/kernel.h>
#include <ciuki/net.h>
#include <ciuki/desktop.h>
#include "../../../sdk/private/ndis_names.h"
static int queue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ return ndis_native_enqueue(ctx,kind,fn,argc,args,ndis_execution_now(),token); }
static int result(void *ctx,uint32_t token,uint32_t *value)
{
    struct ndis_native *n=ctx;
    bool initializing=n->miniport.state==NDIS_MP_INITIALIZING && token==n->miniport.lifecycle;
    if(initializing && !ndis_native_init_hold(n,true)) return 0;
    if(!ndis_native_take_result(n,n->host.generation,token,value)) {
        if(initializing) (void)ndis_native_init_hold(n,false);
        return 0;
    }
    if(initializing) {
        bool discarded=ntimage_discard_init(n->host.image);
        /* Round 24: the export drivers' INIT sections go with the driver's. */
        for(unsigned i=0;discarded && i<n->module_count;i++)
            discarded=n->modules[i]->image.init_discarded || ntimage_discard_init(&n->modules[i]->image);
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
    if(n->irq_attached) (void)n->hardware->mask(n,false);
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
static unsigned pci(void *ctx,bool write,unsigned offset,void *data,unsigned bytes)
{ return write?ndis_native_pci_write(ctx,offset,data,bytes):ndis_native_pci_read(ctx,offset,data,bytes); }
static uint32_t ports(void *ctx,unsigned first,unsigned bytes,bool release)
{
    (void)release;struct ndis_native *n=ctx;
    if(!bytes || first>=65536 || bytes>65536-first) return 0;
    for(unsigned i=0;i<n->host.port_count;i++) if(first==n->host.ports[i].first && first+bytes==n->host.ports[i].end) return first;
    return 0;
}
static uint32_t mmio(void *ctx,uint32_t address,unsigned bytes,bool release)
{
    struct ndis_native *n=ctx;
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        struct ndis_host_map *p=&n->host.mappings[i];
        if(p->kind!=NDIS_HOST_BAR || !p->live || !bytes || bytes!=p->bytes) continue;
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
    struct ndis_native *n=ctx;uint8_t list[128]={1,0,1,0};unsigned count=0;
    for(unsigned i=0;i<6;i++) {
        uint32_t bytes=n->hardware->bar_bytes[i];if(!bytes) continue;
        uint8_t *p=list+8+count*16;
        if(count==7) return 0;
        bool io=!!(n->pci.bar[i]&1);p[0]=io?1:3;p[1]=1;pe_put16(p+2,io?1:0);
        pe_put32(p+4,n->pci.bar[i]&(io?~3u:~15u));pe_put32(p+12,bytes);count++;
    }
    if(count==7 || !n->pci.irq_line) return 0;
    uint8_t *p=list+8+count*16;p[0]=2;p[1]=3;
    pe_put32(p+4,n->pci.irq_line);pe_put32(p+8,n->pci.irq_line);pe_put32(p+12,1);count++;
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
static uint32_t config_insert(struct ndis_native *n,const char *key,const char *name,uint32_t type,uint32_t bytes,
                              int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
static uint32_t config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                             int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{
    struct ndis_native *n=ctx;
    uint32_t status=config_insert(n,key,name,type,bytes,fill,fill_context);
    if(status==NDIS_SUCCESS && !key_transient(n,key)) {                 /* a volatile value needs no record */
        int c=config_component(key);
        if(!strncmp(key,"bus/",4)) n->config_bus_sequence++;             /* round 28: the bus package's record */
        else if(c>=0) n->config_component_sequence[c]++;                /* round 31: the protocol's record */
        else n->config_sequence++;
    }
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
        const int c=config_component(w->key);
        const unsigned part=c>=0?NDIS_CONFIG_PART_COMPONENT((unsigned)c):!strncmp(w->key,"bus/",4)?NDIS_CONFIG_PART_BUS:NDIS_CONFIG_PART_OWN;
        if(part==p->part && !index--) break;
    }
    if(!w) return 0;
    const char *key=w->key;
    if(p->part>=NDIS_CONFIG_PART_COMPONENT(0)) key+=3;                  /* round 31: "<view>/<path>" in the protocol's record */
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
struct config_restore { struct ndis_native *n;const uint8_t *data;unsigned part;bool migrated,moved; };
static bool config_separate_protocol(const struct ndis_native *n)
{ return n->ndis.component_count && n->ndis.component[0].protocol && n->ndis.component[0].protocol!=n->ndis.parameters; }
static int restore_fill(void *ctx,uint8_t *out,uint32_t bytes)
{ const struct config_restore *r=ctx;memcpy(out,r->data,bytes);return 1; }
static int restore_one(void *ctx,const struct ndis_config_entry *e)
{
    struct config_restore *r=ctx;const char *key=e->key;char bus[NDIS_CONFIG_KEY];
    if(r->part==NDIS_CONFIG_PART_BUS) {                                /* round 28: "service/<path>" is "bus/<path>" here */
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
    uint32_t sequence=0;struct config_restore r={n,0,part,false,false};
    if(!n || part>=NDIS_CONFIG_PARTS || !ndis_config_decode(record,bytes,seal,&sequence,0,0)) return 0;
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
    for(unsigned i=0;i<n->module_count;i++) if(ntimage_executable(&n->modules[i]->image,fn)) return true;
    return false;
}
static void bind_fault(void *ctx,const char *why) { struct ndis_native *n=ctx;ndis_mp_fault(&n->miniport,why); }
static void bind_record(void *ctx,const char *what) { record(ctx,what); }
/* Round 30: the adapters' lower edges are the host's miniports (upper.h). */
static uint32_t bind_send(void *ctx,unsigned a,uint32_t p) { struct ndis_native *n=ctx;return ndis_upper_send(&n->upper,a,p); }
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
int ndis_native_miniport_init(struct ndis_native *n)
{
    struct ndis_mp_ops ops={n,queue,result,interrupt,link,record};
    struct ndis_service_ops services={n,pci,ports,mmio,resources,log_event,refuse_device,driver_file,config_write,config_value,0,
                                      register_device,deregister_device};
    if(!ndis_mp_init(&n->miniport,&n->nt,&n->channel,&ops)) return 0;
    n->miniport.raw_irq=n->pci.irq_line;
    if(!ndis_services_init(&n->ndis,&n->miniport,&services,n->runtime_base+256+NDIS_NT_EXPORTS*32)) return 0;
    n->ndis.bus_number=n->pci.bus;
    {
        const uint32_t veneers=n->runtime_base+256+NDIS_NT_EXPORTS*32;
        struct ndis_bind_ops b={n,bind_read,bind_write,bind_alloc,bind_free,bind_now,bind_executable,queue,result,bind_fault,
            bind_record,bind_send,bind_request,bind_reset,bind_returned,bind_instance_start,bind_instance_halt,
            veneers+NDIS_OP_CiukiOpenSend*32u,veneers+NDIS_OP_CiukiOpenSendPackets*32u,veneers+NDIS_OP_CiukiOpenTransferData*32u,
            veneers+NDIS_OP_CiukiOpenReset*32u,veneers+NDIS_OP_CiukiOpenRequest*32u};
        if(!ndis_bind_init(&n->binding,&b)) return 0;
        n->ndis.binding=&n->binding;
        /* The physical adapter's name for protocols, "\Device\{GUID}":
         * name-based from the function's identity until the package record
         * carries the NetCfgInstanceId (ANS stage (b)). */
        char identity[64],name[NDIS_BIND_NAME];uint8_t digest[32];
        ksnprintf(identity,sizeof(identity),"ciukios-netcfg:%02x:%02x.%x:%04x:%04x:%04x:%04x",n->pci.bus,n->pci.dev,
                  n->pci.fn,n->pci.vendor,n->pci.device,n->pci.sub_vendor,n->pci.sub_device);
        sha256(identity,strlen(identity),digest);ndis_upper_device_name(name,digest);
        /* Round 31: package.c ndp_adapter_guid computes the same name for
         * Device Manager's INetCfg (host test netcfg_ids). */
        struct ndis_upper_ops u={n,upper_alloc,upper_free};
        if(n->upper.live) ndis_upper_release(&n->upper);
        if(!ndis_upper_init(&n->upper,&n->binding,&n->ndis,&n->miniport,&ops,&u,name)) return 0;
    }
    /* Stable, host-owned instance name; vendor installation parameters are
     * filled only by the selected f6-07 manifest, never pack-wide defaults. */
    uint16_t name[]={'C','i','u','k','i','O','S',' ','E','t','h','e','r','n','e','t',0};
    uint32_t at=ndis_nt_pool(&n->nt,0,8+sizeof(name),0x7369644e);
    struct ndis_nt_string str={sizeof(name)-2,sizeof(name),at+8};
    if(!at || !n->nt.ops.write(n,at,&str,8) || !n->nt.ops.write(n,at+8,name,sizeof(name))) return 0;
    n->ndis.instance_string=at;return 1;
}
int ndis_native_miniport_start(struct ndis_native *n,uint32_t driver,uint32_t path)
{ return n && ndis_host_live(&n->host) && n->ndis.miniport && ndis_mp_start(&n->miniport,driver,path); }
/* fx-ndis round 25: the orderly unload (native.h). */
enum { UNLOAD_IDLE,UNLOAD_HANDLER,UNLOAD_WALK,UNLOAD_DLL,UNLOAD_DONE,UNLOAD_BUS,UNLOAD_COMPONENTS,UNLOAD_COMPONENT };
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
        n->unload_component=0;n->unload_phase=UNLOAD_COMPONENTS;break;
    case UNLOAD_COMPONENTS:
        while(n->unload_component<n->ndis.component_count && n->unload_component<NDIS_BIND_PROTOCOLS) {
            const struct ndis_component *k=&n->ndis.component[n->unload_component++];
            if(k->entered && k->unload && k->driver && bind_executable(n,k->unload)) {
                uint32_t object=k->driver;
                return unload_call(n,k->unload,1,&object,now,UNLOAD_COMPONENT);
            }
        }
        if(n->miniport.unload && n->miniport.driver_object) {
            uint32_t object=n->miniport.driver_object;
            return unload_call(n,n->miniport.unload,1,&object,now,UNLOAD_HANDLER);
        }
        n->unload_phase=UNLOAD_WALK;break;
    case UNLOAD_COMPONENT:
    case UNLOAD_HANDLER:
    case UNLOAD_DLL: {
        uint32_t status=0;
        if(!ndis_native_take_result(n,n->host.generation,n->unload_token,&status)) {
            if(now<n->unload_due) return -EAGAIN;
            ndis_host_stop(&n->host,n->unload_phase==UNLOAD_HANDLER?"driver-unload-hang":
                                    n->unload_phase==UNLOAD_COMPONENT?"component-unload-hang":"dll-unload-hang",0,n->unload_routine,now);
            return -EIO;
        }
        if(n->unload_phase==UNLOAD_COMPONENT) { n->unload_phase=UNLOAD_COMPONENTS;break; }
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
/* fx-ndis round 25: the bus-driver PnP model's host operations (native.h). */
static int bus_call(void *c,uint32_t routine,unsigned argc,const uint32_t *args,uint32_t *token)
{ struct ndis_native *n=c;return ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,argc,args,ndis_execution_now(),token); }
static int bus_result(void *c,uint32_t token,uint32_t *status)
{ struct ndis_native *n=c;return ndis_native_take_result(n,n->host.generation,token,status); }
static bool bus_live(void *c) { struct ndis_native *n=c;return ndis_host_live(&n->host); }
static void bus_stop(void *c,const char *why,uint32_t routine)
{ struct ndis_native *n=c;ndis_host_stop(&n->host,why,0,routine,ndis_execution_now()); }
void ndis_native_bus_ops(struct ndis_native *n,struct ndis_bus_ops *ops)
{ if(ops) *ops=(struct ndis_bus_ops){n,bus_call,bus_result,bus_live,bus_stop,upper_alloc,upper_free}; }
