/* Native glue for the NDIS scalar upper edge. Foreign callbacks use the
 * existing process dispatcher exclusively. SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "execution.h"
#include "package.h"
#include "config_store.h"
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
        if(!ntimage_discard_init(n->host.image)) {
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
    /* The native registry owns synchronization and pending accounting. */
    return ndis_native_irq_unbind(n);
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
struct ndis_config_write { struct ndis_config_write *next;uint32_t size,type,bytes;char key[NDIS_CONFIG_KEY],name[NDIS_CONFIG_NAME];uint8_t data[]; };
static bool config_same(const struct ndis_config_write *w,const char *key,const char *name)
{ return ciuki_ndis_ansi_compare(w->key,key,0) && ciuki_ndis_ansi_compare(w->name,name,0); }
static uint32_t config_insert(struct ndis_native *n,const char *key,const char *name,uint32_t type,uint32_t bytes,
                              int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
static uint32_t config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                             int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{
    struct ndis_native *n=ctx;
    uint32_t status=config_insert(n,key,name,type,bytes,fill,fill_context);
    if(status==NDIS_SUCCESS) n->config_sequence++;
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
    memset(w,0,sizeof(*w));w->size=size;w->type=type;w->bytes=bytes;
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
static int config_next(void *ctx,unsigned index,struct ndis_config_entry *e)
{
    struct ndp_value_view v;
    if(!config_value(ctx,index,&v)) return 0;
    *e=(struct ndis_config_entry){v.key,v.name,v.type,v.bytes,v.data};return 1;
}
uint32_t ndis_native_config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                                  int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{ return config_write(ctx,key,name,type,bytes,fill,fill_context); }
int ndis_native_config_value(void *ctx,unsigned index,struct ndp_value_view *out) { return config_value(ctx,index,out); }
int ndis_native_config_record(struct ndis_native *n,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes)
{ return n && ndis_config_encode(out,cap,n->config_sequence,seal,config_next,n,bytes); }
struct config_restore { struct ndis_native *n;const uint8_t *data; };
static int restore_fill(void *ctx,uint8_t *out,uint32_t bytes)
{ const struct config_restore *r=ctx;memcpy(out,r->data,bytes);return 1; }
static int restore_one(void *ctx,const struct ndis_config_entry *e)
{
    struct config_restore *r=ctx;struct ndis_config_write *w=r->n->config_writes;
    while(w && !config_same(w,e->key,e->name)) w=w->next;
    if(w) return 1; /* this boot's later write wins */
    r->data=e->data;
    return config_insert(r->n,e->key,e->name,e->type,e->bytes,restore_fill,r)==NDIS_SUCCESS;
}
int ndis_native_config_restore(struct ndis_native *n,const uint8_t seal[32],const uint8_t *record,size_t bytes)
{
    uint32_t sequence=0;struct config_restore r={n,0};
    if(!n || !ndis_config_decode(record,bytes,seal,&sequence,0,0)) return 0;
    if(!ndis_config_decode(record,bytes,seal,&sequence,restore_one,&r)) return 0;
    if(sequence>n->config_sequence) n->config_sequence=sequence;
    if(sequence>n->config_persisted) n->config_persisted=sequence;
    return 1;
}
int ndis_native_miniport_init(struct ndis_native *n)
{
    struct ndis_mp_ops ops={n,queue,result,interrupt,link,record};
    struct ndis_service_ops services={n,pci,ports,mmio,resources,log_event,refuse_device,driver_file,config_write,config_value,0};
    if(!ndis_mp_init(&n->miniport,&n->nt,&n->channel,&ops)) return 0;
    n->miniport.raw_irq=n->pci.irq_line;
    if(!ndis_services_init(&n->ndis,&n->miniport,&services,n->runtime_base+256+NDIS_NT_EXPORTS*32)) return 0;
    n->ndis.bus_number=n->pci.bus;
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
