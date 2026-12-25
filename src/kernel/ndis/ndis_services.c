/* NDIS 5 scalar services. No catch-all exports and no kernel pointers in the
 * driver ABI. Unsupported private/WDM entry points remain load errors.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ndis_services.h"
#include "upper.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <stddef.h>
#include "../../../sdk/private/system_ansi.h"
#include "../../../sdk/private/ndis_names.h"
#include "nt_services.h"
#include "pnp_resources.h"
#include "sysdma.h"
#include "config_store.h"   /* round 33: NDIS_CONFIG_KEY */
#ifndef CIUKI_NDIS_HOST_MODEL
#include "native.h"
static bool dma_enable(struct ndis_services *s)
{
    struct ndis_native *n=s->miniport->nt->host->native;
    if(!n) return false;
    if(s->fullmac) return ndis_native_fullmac_decode(n);
    /* fx-ndis round 32 (teams): a member's own function gets bus mastering. */
    struct ndis_miniport *m=ndis_services_adapter(s);
    return m->team_member?ndis_native_member_decode(n,m):ndis_native_pci_decode(n,true);
}
#else
static bool dma_enable(struct ndis_services *s) { (void)s;return true; }
#endif
static const struct { const char *name;unsigned argc,bytes;bool implemented; } specs[]={
#define ND(name,args,bytes,implemented) {#name,args,bytes,implemented},
#include "ndis_exports.def"
#undef ND
};
static bool live(struct ndis_services *s)
{ return s && s->miniport && ndis_host_live(s->miniport->nt->host); }
static uint32_t fault(struct ndis_services *s,const char *why)
{ if(s && s->miniport) ndis_mp_fault(s->miniport,why);return NDIS_FAILURE; }
static int rd(struct ndis_services *s,uint32_t at,void *out,unsigned bytes)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    if(!live(s) || at<0x10000 || at>=0xc0000000 || bytes>0xc0000000-at ||
       !r->ops.read(r->ops.context,at,out,bytes)) { fault(s,"ndis-service-read");return 0; }
    return 1;
}
static int wr(struct ndis_services *s,uint32_t at,const void *in,unsigned bytes)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    if(!live(s) || at<0x10000 || at>=0xc0000000 || bytes>0xc0000000-at ||
       !r->ops.write(r->ops.context,at,in,bytes)) { fault(s,"ndis-service-write");return 0; }
    return 1;
}
static uint32_t output(struct ndis_services *s,uint32_t at,uint32_t value)
{ return wr(s,at,&value,4)?0:NDIS_FAILURE; }
static uint32_t pool_alloc(struct ndis_services *s,unsigned bytes)
{ return ndis_nt_pool(s->miniport->nt,0,bytes,0x7369644e); }
static int pool_index(struct ndis_services *s,uint32_t handle,bool packet)
{ for(unsigned i=0;i<16;i++) if(s->pool[i].live && s->pool[i].handle==handle && s->pool[i].packet==packet) return (int)i;return -1; }
static int object_index(struct ndis_services *s,uint32_t address,bool packet)
{ for(unsigned i=0;i<64;i++) if(s->object[i].live && s->object[i].address==address && s->object[i].packet==packet) return (int)i;return -1; }
int ndis_veneers(void *memory,uint32_t bytes,uint32_t base,struct ndis_user_export *out,unsigned capacity,unsigned *count)
{
    if(!memory || !out || !count || capacity<NDIS_SERVICE_COUNT || bytes<NDIS_SERVICE_COUNT*32 ||
       base<0x10000 || base>=0xc0000000 || bytes>0xc0000000-base) return 0;
    size_t total;const struct ndis_export *table=ndis_exports(&total);*count=0;
    for(unsigned i=0;i<NDIS_SERVICE_COUNT;i++) {
        if(!specs[i].implemented) continue;
        const struct ndis_export *e=ndis_export_find(table,total,"NDIS.SYS",specs[i].name,0);
        if(!e || !e->implemented || e->stack_bytes!=specs[i].bytes) return 0;
        uint8_t *p=(uint8_t *)memory+i*32;
        /* push ebx; lea ecx,[esp+8]; mov ebx,op; mov eax,NDIS_USER_NDIS;
         * int 80; pop ebx; ret exact stack bytes (or caller-cleaned cdecl). */
        p[0]=0x53;p[1]=0x8d;p[2]=0x4c;p[3]=0x24;p[4]=8;p[5]=0xbb;pe_put32(p+6,i);
        p[10]=0xb8;pe_put32(p+11,0x4e44000a);p[15]=0xcd;p[16]=0x80;p[17]=0x5b;
        p[18]=specs[i].bytes?0xc2:0xc3;
        if(specs[i].bytes) pe_put16(p+19,(uint16_t)specs[i].bytes);
        out[(*count)++]=(struct ndis_user_export){e,base+i*32,specs[i].bytes?21u:19u};
    }
    return 1;
}
static uint32_t veneer(struct ndis_services *s,enum ndis_service_operation op)
{ return s->veneer_base+(uint32_t)op*32; }
int ndis_services_init(struct ndis_services *s,struct ndis_miniport *m,const struct ndis_service_ops *ops,uint32_t base)
{
    if(!s || !m || !ops || !ops->pci || !ops->port || !ops->mmio || !ops->resources || !ops->log ||
       base<0x10000 || base>0xc0000000-NDIS_SERVICE_COUNT*32) return 0;
    *s=(struct ndis_services){.miniport=m,.ops=*ops,.veneer_base=base};
    if(!ndis_services_attach(s,m)) return 0;
    uint8_t resources[128];unsigned count=ops->resources(ops->context,resources,sizeof(resources));
    if(!count || count>sizeof(resources)) return 0;
    s->resource_list=pool_alloc(s,count);
    return s->resource_list && wr(s,s->resource_list,resources,count);
}
struct ndis_miniport *ndis_services_adapter(const struct ndis_services *s)
{ return s->adapter_call?s->adapter_call:s->miniport; }
int ndis_services_attach(struct ndis_services *s,struct ndis_miniport *m)
{
    struct ndis_block32 block;
    if(!s || !m || !rd(s,m->adapter,&block,sizeof(block))) return 0;
#define SLOT(field,op) block.field=veneer(s,NDIS_OP_##op)
    SLOT(indicate_packet,NdisMIndicateReceivePacket);SLOT(send_complete,NdisMSendComplete);
    SLOT(send_resources,NdisMSendResourcesAvailable);SLOT(reset_complete,NdisMResetComplete);
    SLOT(query_complete,NdisMQueryInformationComplete);SLOT(set_complete,NdisMSetInformationComplete);
    SLOT(indicate_status,NdisMIndicateStatus);SLOT(status_complete,NdisMIndicateStatusComplete);
    SLOT(transfer_complete,NdisMTransferDataComplete);SLOT(eth_receive,CiukiEthReceive);SLOT(eth_complete,CiukiEthReceiveComplete);
#undef SLOT
    return wr(s,m->adapter,&block,sizeof(block));
}
/* Packet and buffer pools: a descriptor count of at most 0xffff (ReactOS
 * 0.4.15 drivers/network/ndis/ndis/buffer.c NdisAllocatePacketPoolEx; the
 * Ex form adds the overflow descriptors and clamps the sum to 0xffff), an
 * empty pool included. Descriptors are allocated on demand from the host
 * pool; the live-object table bounds how many exist at once. */
static uint32_t pool_create(struct ndis_services *s,const uint32_t *a,bool packet)
{
    if(output(s,a[1],0)) return NDIS_FAILURE;
    if(a[2]>0xffffu || (packet && a[3]>128)) { output(s,a[0],NDIS_RESOURCES);return 0; }
    unsigned i=0;while(i<16 && s->pool[i].live) i++;
    uint32_t handle=i<16?pool_alloc(s,8):0;
    if(handle) {
        s->pool[i].handle=handle;s->pool[i].maximum=a[2];s->pool[i].protocol=packet?a[3]:0;
        s->pool[i].packet=packet;s->pool[i].used=0;s->pool[i].live=true;
    }
    output(s,a[1],handle);output(s,a[0],handle?NDIS_SUCCESS:NDIS_RESOURCES);return 0;
}
static uint32_t object_create(struct ndis_services *s,const uint32_t *a,bool packet)
{
    int p=pool_index(s,a[2],packet);unsigned i=0;while(i<64 && s->object[i].live) i++;
    uint32_t at=0;
    if(p>=0 && i<64 && s->pool[p].used<s->pool[p].maximum) {
        at=packet?ndis_mp_packet_alloc(s->miniport,a[2],s->pool[p].protocol):ndis_nt_mdl(s->miniport->nt,a[3],a[4]);
        if(at) {
            s->object[i].address=at;s->object[i].pool=a[2];s->object[i].packet=packet;s->object[i].live=true;s->pool[p].used++;
        }
    }
    output(s,a[1],at);output(s,a[0],at?NDIS_SUCCESS:NDIS_RESOURCES);return 0;
}
/* fx-ndis round 19: a buffer (MDL) the host tracks, read and bounds-checked
 * as the NdisQueryBuffer family does. */
static int buffer_view(struct ndis_services *s,uint32_t address,struct ndis_nt_mdl32 *b)
{
    if(s->vxd_call) {
        uint32_t raw[4];if(!rd(s,address,raw,16) || raw[3]>UINT32_MAX-raw[1]) return fault(s,"ndis-vxd-buffer-range"),0;
        memset(b,0,sizeof(*b));b->next=raw[0];b->mapped=raw[1];b->bytes=raw[3];b->offset=raw[1]&4095u;return 1;
    }
    struct ndis_nt_runtime *r=s->miniport->nt;
    unsigned i=0;while(i<NDIS_NT_OBJECTS && (!r->mdl[i].live || r->mdl[i].address!=address)) i++;
    if(i==NDIS_NT_OBJECTS || !rd(s,address,b,sizeof(*b))) { fault(s,"ndis-buffer-owned");return 0; }
    if(b->bytes>r->mdl[i].bytes || b->mapped!=r->mdl[i].buffer) { fault(s,"ndis-buffer-bounds");return 0; }
    return 1;
}
/* NdisGetFirstBufferFromPacket(Safe): the first buffer, its address and
 * length, and the chain's total (ReactOS buffer.c). The chain is at most
 * as long as the host's buffer table; a longer one is a cycle. */
static uint32_t first_buffer(struct ndis_services *s,const uint32_t *a)
{
    struct ndis_packet32 p;struct ndis_nt_mdl32 b;
    if(!rd(s,a[0],&p,s->vxd_call?32u:56u)) return NDIS_FAILURE;
    uint32_t first=p.head,va=0,length=0,total=0,next=p.head;
    for(unsigned n=0;next;n++) {
        if(n>NDIS_NT_OBJECTS) return fault(s,"ndis-buffer-chain");
        if(!buffer_view(s,next,&b)) return NDIS_FAILURE;
        if(next==first) { va=b.mapped;length=b.bytes; }
        if(total>UINT32_MAX-b.bytes) return fault(s,"ndis-buffer-chain");
        total+=b.bytes;next=b.next;
    }
    if(output(s,a[1],first) || output(s,a[2],va) || output(s,a[3],length)) return NDIS_FAILURE;
    return output(s,a[4],total);
}
/* NdisCopyFromPacketToPacket(Safe) (ReactOS buffer.c): skip each offset
 * through its chain, then copy min(remaining, source buffer, destination
 * buffer) at a time; *BytesCopied is 0 when an offset lies beyond a chain. */
static uint32_t packet_copy(struct ndis_services *s,const uint32_t *a)
{
    struct ndis_packet32 dp,sp;struct ndis_nt_mdl32 db,sb;
    if(output(s,a[5],0) || !rd(s,a[0],&dp,s->vxd_call?32u:56u) || !rd(s,a[3],&sp,s->vxd_call?32u:56u)) return NDIS_FAILURE;
    uint32_t dbuf=dp.head,sbuf=sp.head,doff=a[1],soff=a[4],left=a[2],total=0;
    unsigned steps=0;
    for(;;) { /* skip to the destination offset */
        if(!dbuf) return 0;
        if(++steps>NDIS_NT_OBJECTS+1 || !buffer_view(s,dbuf,&db)) return steps>NDIS_NT_OBJECTS+1?fault(s,"ndis-buffer-chain"):NDIS_FAILURE;
        if(doff<db.bytes) break;
        doff-=db.bytes;dbuf=db.next;
    }
    steps=0;
    for(;;) {
        if(!sbuf) return 0;
        if(++steps>NDIS_NT_OBJECTS+1 || !buffer_view(s,sbuf,&sb)) return steps>NDIS_NT_OBJECTS+1?fault(s,"ndis-buffer-chain"):NDIS_FAILURE;
        if(soff<sb.bytes) break;
        soff-=sb.bytes;sbuf=sb.next;
    }
    uint32_t dsize=db.bytes-doff,ssize=sb.bytes-soff,dat=db.mapped+doff,sat=sb.mapped+soff;
    unsigned guard=0;
    while(left) {
        uint32_t count=left<ssize?left:ssize;if(dsize<count) count=dsize;
        for(uint32_t done=0;done<count;) {
            uint8_t chunk[256];uint32_t take=count-done>sizeof(chunk)?(uint32_t)sizeof(chunk):count-done;
            if(!rd(s,sat+done,chunk,take) || !wr(s,dat+done,chunk,take)) return NDIS_FAILURE;
            done+=take;
        }
        total+=count;left-=count;
        if(!left) break;
        if(++guard>2*NDIS_NT_OBJECTS+2) return fault(s,"ndis-buffer-chain");
        dsize-=count;dat+=count;
        if(!dsize) {
            if(!db.next) break;
            dbuf=db.next;if(!buffer_view(s,dbuf,&db)) return NDIS_FAILURE;
            dat=db.mapped;dsize=db.bytes;
        }
        ssize-=count;sat+=count;
        if(!ssize) {
            if(!sb.next) break;
            sbuf=sb.next;if(!buffer_view(s,sbuf,&sb)) return NDIS_FAILURE;
            sat=sb.mapped;ssize=sb.bytes;
        }
    }
    return output(s,a[5],total);
}
static uint32_t object_free(struct ndis_services *s,uint32_t address,bool packet)
{
    int i=object_index(s,address,packet);
    if(i<0) return fault(s,"ndis-object-free");
    int p=pool_index(s,s->object[i].pool,packet);
    if(p<0 || !s->pool[p].used || !(packet?ndis_mp_packet_free(s->miniport,address):ndis_nt_free_mdl(s->miniport->nt,address)))
        return fault(s,"ndis-object-owned");
    s->object[i].live=false;s->pool[p].used--;return 0;
}
static uint32_t pool_free(struct ndis_services *s,uint32_t handle,bool packet)
{
    int i=pool_index(s,handle,packet);
    if(i<0 || s->pool[i].used || !ndis_nt_free(s->miniport->nt,handle)) return fault(s,"ndis-pool-owned");
    s->pool[i].live=false;return 0;
}
static int config_handle(struct ndis_services *s,uint32_t handle)
{ for(unsigned i=0;i<16;i++) if(s->configuration[i].handle && s->configuration[i].handle==handle) return (int)i;return -1; }
/* fx-ndis round 20: a handle reads the adapter view (the adapter's driver
 * key) or, from NdisOpenProtocolConfiguration, the service view (the
 * service key). Round 30 (stage (b)) put the components in their own
 * packages; round 31 (lead decisions 2 and 5, Intel ANS stage (c)) gives
 * each handle its sources and the key its writes are kept under:
 *
 *   view 0  the host package's "adapter/" (the adapter's driver key);
 *   view 1  the host package's "service/" (its service key);
 *   view 2  a virtual miniport's driver key: for an instance \Device\{G}
 *           of component c, the protocol's "instance/{G}" values (the
 *           instance key its notify object filled: Windows gives each
 *           virtual adapter instance its own driver key), then the virtual
 *           package's "adapter/" values (its INF defaults); without an
 *           instance record, the virtual package's (or the host's
 *           "virtual/") values alone;
 *   view 3  component c's per-binding key, Services\<protocol>\Parameters\
 *           Adapters\<adapter> (its "binding/<adapter>" values);
 *   view 4  component c's own service key ("service/" of its record);
 *   view 5  round 32 (teams): a team member's own driver key: the package's
 *           "adapter/" values (its INF defaults), its writes kept as
 *           "@<bus>:<dev>.<fn>/adapter/<path>" (binding holds the tag),
 *           as Windows gives every adapter instance its own driver key
 *           (Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\NNNN).
 *
 * A component's writes are kept as "#<c>/<view>/<path>" (written values,
 * native_ndis.c), persisted in that protocol package's own record without
 * the prefix, as Windows keeps them under the protocol's service key
 * (round 31 decision 5). */
#define CONFIG_ROOT 64u
struct config_view { const struct ndp_manifest *m[2];char root[2][CONFIG_ROOT];unsigned count;char tag[CONFIG_ROOT]; };
static const struct ndis_component *component_of(struct ndis_services *s,unsigned c)
{ return c<s->component_count && c<NDIS_BIND_PROTOCOLS?&s->component[c]:0; }
/* out = a b c (truncated to CONFIG_ROOT-1 bytes; libc-free for the host model). */
static void config_text3(char out[CONFIG_ROOT],const char *a,const char *b,const char *c)
{
    size_t n=0;const char *parts[3]={a,b,c};
    for(unsigned i=0;i<3;i++) for(const char *p=parts[i];p && *p && n+1<CONFIG_ROOT;p++) out[n++]=*p;
    out[n]=0;
}
static void config_view_of(struct ndis_services *s,unsigned handle,struct config_view *v)
{
    const unsigned view=s->configuration[handle].view,c=s->configuration[handle].component;
    const char *binding=s->configuration[handle].binding;
    const struct ndis_component *k=component_of(s,c);
    char prefix[4]={'#',(char)('0'+(c<10?c:0)),'/',0};
    memset(v,0,sizeof(*v));
    switch(view) {
    case 1:v->m[0]=s->parameters;config_text3(v->root[0],"service/",0,0);config_text3(v->tag,"service/",0,0);break;
    case 2:
        if(k && k->protocol && binding[0]) {
            v->m[v->count]=k->protocol;config_text3(v->root[v->count++],NDP_VIEW_INSTANCE,binding,0);
            config_text3(v->tag,prefix,NDP_VIEW_INSTANCE,binding);
        } else config_text3(v->tag,"virtual/",0,0);
        if(k && k->virtual_package) { v->m[v->count]=k->virtual_package;config_text3(v->root[v->count++],"adapter/",0,0); }
        else { v->m[v->count]=s->parameters;config_text3(v->root[v->count++],"virtual/",0,0); }
        return;
    case 3:
        v->m[0]=k && k->protocol?k->protocol:s->parameters;config_text3(v->root[0],NDP_VIEW_BINDING,binding,0);
        if(k && k->protocol) config_text3(v->tag,prefix,NDP_VIEW_BINDING,binding);
        else config_text3(v->tag,NDP_VIEW_BINDING,binding,0);
        break;
    case 4:v->m[0]=k?k->protocol:0;config_text3(v->root[0],"service/",0,0);config_text3(v->tag,prefix,"service/",0);break;
    case 5:   /* round 33 (decision 4b): the member's own package, when the host knows it */
        v->m[0]=s->configuration[handle].source?s->configuration[handle].source:s->parameters;
        config_text3(v->root[0],"adapter/",0,0);config_text3(v->tag,binding,"/adapter/",0);break;
    default:v->m[0]=s->parameters;config_text3(v->root[0],"adapter/",0,0);config_text3(v->tag,"adapter/",0,0);break;
    }
    v->count=v->m[0]?1:0;
}
/* key below root: root ending in '/' is a view prefix ("adapter/"),
 * otherwise a key whose subkeys follow a backslash; *rest the path below. */
static bool config_under(const char *key,const char *root,const char **rest)
{
    size_t n=strlen(root);
    for(size_t i=0;i<n;i++) if(!key[i] || ciuki_ndis_ansi_upper((uint8_t)key[i])!=ciuki_ndis_ansi_upper((uint8_t)root[i])) return false;
    if((n && root[n-1]=='/') || !key[n]) { *rest=key+n;return true; }
    if(key[n]=='\\') { *rest=key+n+1;return true; }
    return false;
}
/* root and path joined as a value key (at most cap-1 bytes); 0 when longer. */
static int config_join(char *out,size_t cap,const char *root,const char *path)
{
    size_t r=strlen(root),p=strlen(path);bool slash=p && r && root[r-1]!='/';
    if(r+(slash?1u:0u)+p>=cap) return 0;
    memcpy(out,root,r);if(slash) out[r++]='\\';
    memcpy(out+r,path,p+1);return 1;
}
struct config_text { uint16_t text[128];unsigned length; };
/* Compare Unicode at its NT simple-uppercase boundary, without first forcing
 * a lookup spelling into the ACP. U+017F and U+03BC can alias an ACP spelling
 * through casing even though those original code points are not in CP1252. */
static bool config_equal(const char *candidate,const uint16_t *name,unsigned length,bool prefix)
{
    for(unsigned i=0;i<length;i++)
        if(!candidate[i] || ciuki_ndis_ansi_upper((uint8_t)candidate[i])!=cu_unicode_upper(name[i])) return false;
    return !candidate[length] || (prefix && candidate[length]=='\\');
}
/* 1: valid counted text, 0: embedded NUL, -1: malformed user input. */
static int config_text(struct ndis_services *s,uint32_t address,struct config_text *out)
{
    struct ndis_nt_string text;size_t produced,required;
    if(!rd(s,address,&text,8) || (text.length&1) || text.length>text.maximum || text.length>sizeof(out->text) ||
       (text.length && !rd(s,text.buffer,out->text,text.length))) { fault(s,"ndis-configuration-string");return -1; }
    enum ciuki_ansi_result result=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),out->text,text.length/2,
                                                       NULL,0,&produced,&required);
    if(result==CIUKI_ANSI_INVALID) { fault(s,"ndis-configuration-string");return -1; }
    out->length=text.length/2;
    for(unsigned i=0;i<out->length;i++) if(!out->text[i]) return 0;
    return 1;
}
static int config_parameter(struct ndis_services *s,unsigned handle,const uint16_t *name,unsigned length,struct ndp_value_view *out)
{
    struct config_view v;config_view_of(s,handle,&v);const char *path=s->configuration[handle].path,*rest;
    if(s->isa && !path[0] && (s->configuration[handle].view==0 || s->configuration[handle].view==5)) {
        uint32_t value=0;bool supplied=false;
        if(config_equal("BusType",name,length,false) || config_equal("InterfaceType",name,length,false)) {
            value=s->pcmcia?8u:s->isa_pnp?14u:1u;supplied=true;
        } else for(unsigned k=0;k<v.count && !supplied;k++) {
            const struct ndp_manifest *m=v.m[k];
            for(unsigned i=0;m && i<m->parameter_count;i++) {
                struct ndp_value_view p;
                if(!ndp_value_at(m,i,&p) || !ciuki_ndis_ansi_compare(p.name,"resc",0) || p.bytes!=4 ||
                   !ciuki_ndis_ansi_compare(p.key,"adapter/NDI\\params",1)) continue;
                if(config_equal(p.key+19,name,length,false)) supplied=ndis_cm_resc_value(s->isa,pe_u32(p.data),0,&value)!=0;
            }
        }
        if(supplied) {
            pe_put32(s->isa_value,value);*out=(struct ndp_value_view){"adapter/","",NDP_DWORD,4,s->isa_value};return 1;
        }
    }
    /* fx-ndis round 20: values the driver wrote (NdisWriteConfiguration)
     * replace the installed ones, as a registry value does. */
    struct ndp_value_view w;
    for(unsigned i=0;s->ops.config_value && s->ops.config_value(s->ops.context,i,&w);i++)
        if(config_under(w.key,v.tag,&rest) && ciuki_ndis_ansi_compare(rest,path,0) && config_equal(w.name,name,length,false)) { *out=w;return 1; }
    for(unsigned k=0;k<v.count;k++) {
        unsigned count=v.m[k] && v.m[k]->parameter_count<=UINT16_MAX?v.m[k]->parameter_count:0;
        for(unsigned i=0;i<count;i++) {
            struct ndp_value_view p;
            if(!ndp_value_at(v.m[k],i,&p)) return 0;
            if(p.type!=NDP_PRIVATE_KEY && config_under(p.key,v.root[k],&rest) && ciuki_ndis_ansi_compare(rest,path,0) &&
               config_equal(p.name,name,length,false)) { *out=p;return 1; }
        }
    }
    return 0;
}
static uint32_t config_open(struct ndis_services *s,unsigned view,unsigned component,const char *path,const char *binding,unsigned name_bytes)
{
    unsigned slot=0;while(slot<16 && s->configuration[slot].handle) slot++;
    if(slot==16 || strlen(path)>=NDIS_CONFIG_PATH || strlen(binding)>=NDIS_BIND_NAME) return 0;
    uint32_t handle=pool_alloc(s,16+name_bytes+2);
    if(handle) {
        s->configuration[slot].handle=handle;s->configuration[slot].view=(uint8_t)view;s->configuration[slot].component=(uint8_t)component;
        memcpy(s->configuration[slot].path,path,strlen(path)+1);memcpy(s->configuration[slot].binding,binding,strlen(binding)+1);
    }
    return handle;
}
/* The direct subkey of parent under a source key below a view root:
 * child [start, *end) of rest, 0 when rest is not below parent. */
static int config_child(const char *rest,const char *parent,size_t *start,size_t *end)
{
    size_t n=strlen(parent);
    if(n && (!ciuki_ndis_ansi_compare(rest,parent,1) || rest[n]!='\\')) return 0;
    *start=n?n+1:0;if(!rest[*start]) return 0;
    *end=*start;while(rest[*end] && rest[*end]!='\\') (*end)++;
    return 1;
}
/* Is the child of entry (k, i) a repeat of an earlier entry's? */
static bool config_child_seen(const struct config_view *v,unsigned k,unsigned i,const char *parent,const char *child,size_t bytes)
{
    for(unsigned kk=0;kk<=k;kk++) {
        unsigned last=kk==k?i:(v->m[kk]?v->m[kk]->parameter_count:0);
        for(unsigned j=0;j<last;j++) {
            struct ndp_value_view p;const char *rest;size_t a,b;
            if(!ndp_value_at(v->m[kk],j,&p) || !config_under(p.key,v->root[kk],&rest) || !config_child(rest,parent,&a,&b)) continue;
            if(b-a!=bytes) continue;
            bool same=true;
            for(size_t q=0;q<bytes && same;q++) same=ciuki_ndis_ansi_upper((uint8_t)rest[a+q])==ciuki_ndis_ansi_upper((uint8_t)child[q]);
            if(same) return true;
        }
    }
    return false;
}
static uint32_t config_subkey(struct ndis_services *s,const uint32_t *a,bool by_index)
{
    int parent=config_handle(s,a[1]);
    if(parent<0 || s->miniport->nt->host->irql>1) return fault(s,"ndis-configuration-handle");
    struct config_view v;config_view_of(s,(unsigned)parent,&v);
    const char *path=s->configuration[parent].path;size_t parent_bytes=strlen(path);
    char found_path[NDIS_CONFIG_PATH],child[NDIS_CONFIG_PATH];bool found=false;size_t child_bytes=0;
    struct config_text name;
    if(!by_index) {
        int text=config_text(s,a[2],&name);if(text<0) return NDIS_FAILURE;
        if(!text) return output(s,a[0],NDIS_FAILURE);
        /* Reject absolute, empty-component and traversal paths. A missing
         * legitimate subkey is an ordinary failure, not an adapter fault. */
        size_t component=0;
        for(size_t i=0;i<=name.length;i++) {
            unsigned c=i<name.length?name.text[i]:0;
            if(c=='\\' || !c) {
                if(!component || (component==1 && name.text[i-1]=='.') ||
                   (component==2 && name.text[i-1]=='.' && name.text[i-2]=='.')) return output(s,a[0],NDIS_FAILURE);
                component=0;
            } else {
                if(c<32 || c==127 || c=='/' || c==':' || c=='*' || c=='?') return output(s,a[0],NDIS_FAILURE);
                component++;
            }
        }
        if(parent_bytes+(parent_bytes?1:0)+name.length>=NDIS_CONFIG_PATH) return output(s,a[0],NDIS_FAILURE);
    }
    unsigned index=0;
    for(unsigned k=0;k<v.count && !found;k++) {
        unsigned count=v.m[k] && v.m[k]->parameter_count<=UINT16_MAX?v.m[k]->parameter_count:0;
        for(unsigned i=0;i<count && !found;i++) {
            struct ndp_value_view p;const char *rest;size_t start,end;
            if(!ndp_value_at(v.m[k],i,&p) || !config_under(p.key,v.root[k],&rest) || !config_child(rest,path,&start,&end)) continue;
            if(!by_index) {
                if(!config_equal(rest+start,name.text,name.length,true)) continue;
                size_t bytes=start+name.length;
                if(bytes>=NDIS_CONFIG_PATH) continue;
                memcpy(found_path,rest,bytes);found_path[bytes]=0;found=true;
            } else {
                if(config_child_seen(&v,k,i,path,rest+start,end-start)) continue;
                if(index++!=a[2] || end>=NDIS_CONFIG_PATH) continue;
                memcpy(found_path,rest,end);found_path[end]=0;child_bytes=end-start;memcpy(child,rest+start,child_bytes);child[child_bytes]=0;
                found=true;
            }
        }
    }
    if(!found) return output(s,a[0],NDIS_FAILURE);
    unsigned name_bytes=by_index?(unsigned)child_bytes*2:0;
    uint32_t handle=config_open(s,s->configuration[parent].view,s->configuration[parent].component,found_path,
                                s->configuration[parent].binding,name_bytes);
    if(!handle) return output(s,a[0],NDIS_FAILURE);
    { int child_slot=config_handle(s,handle);                          /* round 33: the same key's package */
      if(child_slot>=0) s->configuration[child_slot].source=s->configuration[parent].source; }
    if(by_index) {
        uint8_t text[256]={0};size_t produced,required;
        if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),child,child_bytes,text,sizeof(text)-2,
            &produced,&required)!=CIUKI_ANSI_OK) return fault(s,"ndis-configuration-key");
        struct ndis_nt_string string={(uint16_t)produced,(uint16_t)(produced+2),handle+16};
        if(!wr(s,handle+16,text,(unsigned)produced+2) || !wr(s,a[3],&string,8)) return NDIS_FAILURE;
    }
    if(!live(s)) return NDIS_FAILURE;
    if(output(s,a[by_index?4:3],handle)) return NDIS_FAILURE;
    return output(s,a[0],NDIS_SUCCESS);
}
/* fx-ndis round 20: a REG_SZ value read as NdisParameterInteger (base 10)
 * or NdisParameterHexInteger (base 16) whose characters are all digits of
 * that base (NULs skipped) is returned as NdisParameterInteger, converted as
 * RtlUnicodeStringToInteger does (ReactOS 0.4.15 drivers/network/ndis/ndis/
 * config.c NdisReadConfiguration and IsValidNumericString). INF Ndi
 * parameters are REG_SZ; drivers read them as integers. */
static int config_numeric(const struct ndp_value_view *p,uint32_t requested,uint32_t *value)
{
    uint32_t base=requested==0?10:requested==1?16:0,total=0;bool digits=false,ended=false;
    if(!base || p->type!=NDP_STRING || p->bytes<2) return 0;
    for(uint32_t i=0;i<p->bytes;i++) {
        uint8_t c=p->data[i];
        if(!c) { ended=true;continue; }
        uint32_t d=c>='0' && c<='9'?c-'0':c>='A' && c<='F'?c-'A'+10:c>='a' && c<='f'?c-'a'+10:99;
        if(d>=base) return 0;
        if(!ended) { total=total*base+d;digits=true; }
    }
    if(!digits) return 0;
    *value=total;return 1;
}
static uint32_t read_configuration(struct ndis_services *s,const uint32_t *a)
{
    int handle=config_handle(s,a[2]);
    if(handle<0 || s->miniport->nt->host->irql) return fault(s,"ndis-configuration-handle");
    struct config_text key;int text=config_text(s,a[3],&key);if(text<0) return NDIS_FAILURE;
    struct ndp_value_view found;uint32_t type,bytes;
    if(!text || !config_parameter(s,(unsigned)handle,key.text,key.length,&found) || !ndis_config_measure(&found,&type,&bytes))
        return output(s,a[0],NDIS_FAILURE);
    uint32_t numeric=0;bool converted=config_numeric(&found,a[4],&numeric);
    if(converted) { type=0;bytes=4; }
    unsigned slot=0;while(slot<32 && s->config_value[slot].address) slot++;
    uint32_t at=slot<32?pool_alloc(s,16+bytes):0;
    if(!at) { output(s,a[0],NDIS_RESOURCES);return 0; }
    /* The stored type is returned (DWORD as integer, MULTI_SZ, binary); only
     * a numeric REG_SZ read as an integer is converted (config_numeric,
     * round 20). The separate Win9x entry ABI keeps its own rules. */
    uint32_t value[3]={type,0,0};uint8_t piece[256];
    if(converted) value[1]=numeric;
    else if(type<=1) {
        if(bytes!=4 || !ndis_config_piece(&found,0,piece,4)) return fault(s,"ndis-configuration-type");
        value[1]=pe_u32(piece);
    } else if(type==2 || type==3) {
        value[1]=bytes|(bytes<<16);value[2]=at+16;
    } else if(type==4) { value[1]=bytes;value[2]=at+16; }
    else return fault(s,"ndis-configuration-type");
    s->config_value[slot].address=at;s->config_value[slot].handle=a[2];
    if(!wr(s,at,value,12)) return NDIS_FAILURE;
    /* fx-ndis round 14: the data in pieces (a v8 value may be 64 KiB). */
    for(uint32_t done=0;!converted && done<bytes;) {
        uint32_t n=bytes-done;if(n>sizeof(piece)) n=sizeof(piece);
        if(!ndis_config_piece(&found,done,piece,n) || !wr(s,at+16+done,piece,n)) return NDIS_FAILURE;
        done+=n;
    }
    output(s,a[1],at);output(s,a[0],NDIS_SUCCESS);return 0;
}
/* NdisWriteConfiguration (ReactOS 0.4.15 drivers/network/ndis/ndis/config.c;
 * Microsoft NdisWriteConfiguration): NdisParameterInteger and HexInteger are
 * stored as REG_SZ text in base 10 and 16 (RtlIntegerToUnicodeString,
 * uppercase, no prefix), String as REG_SZ, MultiString as REG_MULTI_SZ,
 * Binary as REG_BINARY; another type is NDIS_STATUS_NOT_SUPPORTED. The
 * value replaces one of the same name under the handle's key, or adds it.
 * CiukiOS registry strings are in the system ANSI code page: a character it
 * cannot represent fails the write (NDIS_STATUS_FAILURE), as Windows 98's
 * ANSI registry refuses it (round 16 decision 1). PASSIVE_LEVEL only. */
struct config_source { struct ndis_services *s;uint32_t buffer,units;bool multi;const char *text; };
static int config_fill(void *ctx,uint8_t *out,uint32_t bytes)
{
    struct config_source *c=ctx;
    if(c->text) { for(uint32_t i=0;i<bytes;i++) out[i]=(uint8_t)c->text[i];return 1; }
    uint32_t done=0;
    if(!c->multi || c->units) for(uint16_t chunk[128];done<c->units;) {
        uint32_t n=c->units-done;if(n>128) n=128;size_t produced,required;
        if(!rd(c->s,c->buffer+done*2,chunk,n*2) ||
           ciuki_ansi_from_utf16(ciuki_system_ansi_page(),chunk,n,out+done,bytes-done,&produced,&required)!=CIUKI_ANSI_OK ||
           produced!=n) return 0;
        done+=n;
    }
    /* REG_SZ gains its terminator; REG_MULTI_SZ its final empty string. */
    while(done<bytes) out[done++]=0;
    return 1;
}
static int config_fill_binary(void *ctx,uint8_t *out,uint32_t bytes)
{ struct config_source *c=ctx;return !bytes || rd(c->s,c->buffer,out,bytes); }
static uint32_t write_configuration(struct ndis_services *s,const uint32_t *a)
{
    int handle=config_handle(s,a[1]);
    if(handle<0 || s->miniport->nt->host->irql) return fault(s,"ndis-configuration-handle");
    struct config_text key;int text=config_text(s,a[2],&key);if(text<0) return NDIS_FAILURE;
    uint32_t parameter[3];if(!rd(s,a[3],parameter,12)) return NDIS_FAILURE;
    char name[sizeof(key.text)/sizeof(key.text[0])*1+1],full[NDIS_CONFIG_KEY],digits[12];   /* round 33: a member's tagged key too */size_t produced,required;
    if(!text || !key.length || ciuki_ansi_from_utf16(ciuki_system_ansi_page(),key.text,key.length,name,sizeof(name)-1,
        &produced,&required)!=CIUKI_ANSI_OK) return output(s,a[0],NDIS_FAILURE);
    name[produced]=0;
    struct config_view view;config_view_of(s,(unsigned)handle,&view);
    if(!config_join(full,sizeof(full),view.tag,s->configuration[handle].path)) return output(s,a[0],NDIS_FAILURE);
    struct config_source source={.s=s};uint32_t type,bytes;
    switch(parameter[0]) {
    case 0:case 1: {
        /* RtlIntegerToUnicodeString: unsigned digits, uppercase hex. */
        unsigned base=parameter[0]?16:10,n=0;char rev[12];uint32_t v=parameter[1];
        do { rev[n++]="0123456789ABCDEF"[v%base];v/=base; } while(v);
        for(unsigned i=0;i<n;i++) digits[i]=rev[n-1-i];
        digits[n]=0;source.text=digits;type=NDP_STRING;bytes=n+1;break;
    }
    case 2:case 3: {
        uint16_t length=(uint16_t)parameter[1];
        if(length&1) return output(s,a[0],NDIS_FAILURE);
        source.buffer=parameter[2];source.units=length/2u;source.multi=parameter[0]==3;
        type=parameter[0]==2?NDP_STRING:NDP_MULTI_STRING;
        /* The counted text plus its terminator (REG_SZ), or the terminators
         * a REG_MULTI_SZ still lacks (the last string's, the list's). */
        uint32_t extra=1;
        if(source.multi) {
            uint16_t last=1,before=1;
            if(source.units>=1 && !rd(s,source.buffer+(source.units-1)*2,&last,2)) return NDIS_FAILURE;
            if(source.units>=2 && !rd(s,source.buffer+(source.units-2)*2,&before,2)) return NDIS_FAILURE;
            extra=!source.units || last?2:(source.units==1 || before)?1:0;
        }
        bytes=source.units+extra;break;
    }
    case 4:
        source.buffer=parameter[2];source.units=(uint16_t)parameter[1];type=NDP_BINARY;bytes=source.units;
        break;
    default:return output(s,a[0],NDIS_NOT_SUPPORTED);
    }
    if(!s->ops.config_write) return output(s,a[0],NDIS_RESOURCES);
    uint32_t status=type==NDP_BINARY?s->ops.config_write(s->ops.context,full,name,type,bytes,config_fill_binary,&source):
        s->ops.config_write(s->ops.context,full,name,type,bytes,config_fill,&source);
    if(!live(s)) return NDIS_FAILURE;
    return output(s,a[0],status);
}
/* NdisMAllocateSharedMemory's common buffer: a pinned pool run (the initial
 * arena or an expansion run; each is physically contiguous). fx-ndis round
 * 21 (lead decision 2): Cached FALSE is served from the same write-back
 * memory. x86 PCI bus-master DMA is cache-coherent (the chipset snoops the
 * processor caches), Linux's dma_alloc_coherent returns write-back memory
 * on x86 for the same reason, and an uncached alias of the write-back
 * direct map is what the Intel SDM (Vol. 3A 11.12.4, "Programming the PAT")
 * warns against; so no UC mapping is created. *at 0 when nothing was
 * allocated; 0 return: the host faulted. */
static int shared_allocate(struct ndis_services *s,uint32_t bytes,uint32_t cached,uint32_t *at,uint32_t physical[2],uint32_t fullmac_adapter)
{
    struct ndis_miniport *m=ndis_services_adapter(s);struct ndis_nt_runtime *r=m->nt;
    unsigned i=0;while(i<16 && s->shared[i].live) i++;
    *at=0;physical[0]=physical[1]=0;
    if((fullmac_adapter || (m->attributes_set && (m->attributes&NDIS_BUS_MASTER))) && i<16 && bytes) {
        *at=pool_alloc(s,bytes);
        if(*at && !ndis_nt_pool_physical(r,*at,bytes,&physical[0],NULL)) { ndis_nt_free(r,*at);*at=0; }
        if(*at) {
            struct mm_pin p={.generation=m->generation,.first_pfn=physical[0]/4096,
                .pages=((physical[0]&4095)+bytes+4095)/4096,.direction=MM_PIN_BIDIRECTIONAL,.alignment=1,
                .address_mask=fullmac_adapter && s->isa?0xffffffu:UINT32_MAX};
            if(!mm_pin || mm_pin(&p)) { ndis_nt_free(r,*at);*at=0;physical[0]=0; }
            else { s->shared[i].address=*at;s->shared[i].bytes=bytes;s->shared[i].physical=physical[0];
                s->shared[i].cached=(cached&255)!=0;s->shared[i].pin=p;s->shared[i].live=true;
                s->shared[i].owner=fullmac_adapter?fullmac_adapter:m->adapter; }
        }
    }
    if(*at && !dma_enable(s)) {
        /* Preserve the pin record on an unpin failure; quarantine must
         * retain the allocation rather than losing its ledger ownership. */
        if(mm_unpin && !mm_unpin(&s->shared[i].pin,m->generation)) {
            s->shared[i].live=false;(void)ndis_nt_free(r,*at);
        }
        *at=0;physical[0]=physical[1]=0;fault(s,"ndis-bus-master-enable");return 0;
    }
    return 1;
}
/* NdisMGetDeviceProperty (ReactOS 0.4.15 drivers/network/ndis/ndis/
 * miniport.c; Microsoft NdisMGetDeviceProperty): each non-NULL output gets
 * the adapter's PDO (the PCI bus driver's: FILE_DEVICE_CONTROLLER,
 * DO_BUS_ENUMERATED_DEVICE, as ReactOS drivers/bus/pci/fdo.c creates it),
 * NDIS's FDO (FILE_DEVICE_PHYSICAL_NETCARD, attached above the PDO), the
 * next device object below the FDO (the PDO: no filter is attached), and
 * the CM_RESOURCE_LISTs: one full descriptor (PCIBus, the bus number) with
 * the partial list NdisMQueryAdapterResources returns, raw and translated.
 * The x86 HAL translates port and memory ranges unchanged and an ISA/PCI
 * interrupt line L to vector 0x30+L at IRQL 27-L (ReactOS hal/halx86
 * PRIMARY_VECTOR_BASE and VECTOR2IRQL). The records stay in the host's pool
 * for its lifetime, as the miniport block's do. */
static uint32_t member_property(struct ndis_services *s,struct ndis_miniport *m,const uint32_t *a);
static uint32_t device_property(struct ndis_services *s,const uint32_t *a)
{
    struct ndis_miniport *m=ndis_services_adapter(s);struct ndis_nt_runtime *r=m->nt;
    if(a[0]!=m->adapter || r->host->irql) return fault(s,"ndis-device-property");
    if(m->team_member) return member_property(s,m,a);                   /* round 32: its own device objects */
    m=s->miniport;
    /* fx-ndis round 25: below a bus driver, the child PDO it enumerated is
     * the miniport's PDO and next device; NDIS's FDO is attached above it
     * (StackSize one more), as NDIS's AddDevice attaches it on Windows. */
    if(r->device_child) {
        uint8_t object[NDIS_NT_DEVICE_OBJECT],stack=0;uint32_t above=0;
        if(!r->device_fdo) {
            uint32_t fdo=pool_alloc(s,NDIS_NT_DEVICE_OBJECT);
            if(!fdo) return fault(s,"ndis-device-property-pool");
            if(!rd(s,r->device_child+0x30,&stack,1) || !stack || stack>7) return fault(s,"ndis-device-property-child");
            ndis_nt_device_object(object,(uint8_t)(stack+1),0x17,0,0);if(!wr(s,fdo,object,sizeof(object))) return NDIS_FAILURE;
            r->device_fdo=fdo;
        }
        if(!rd(s,r->device_child+0x10,&above,4) || (above && above!=r->device_fdo)) return fault(s,"ndis-device-property-child");
        if(!above && !wr(s,r->device_child+0x10,&r->device_fdo,4)) return NDIS_FAILURE;
    } else if(r->device_pdo && !r->device_fdo) return fault(s,"ndis-device-property-bus");   /* a bus host before its child */
    if(!r->device_pdo && !r->device_child) {
        uint8_t object[NDIS_NT_DEVICE_OBJECT];
        uint32_t pdo=pool_alloc(s,NDIS_NT_DEVICE_OBJECT),fdo=pool_alloc(s,NDIS_NT_DEVICE_OBJECT);
        if(!pdo || !fdo) return fault(s,"ndis-device-property-pool");
        ndis_nt_device_object(object,1,0x04,0x1000,fdo);if(!wr(s,pdo,object,sizeof(object))) return NDIS_FAILURE;
        ndis_nt_device_object(object,2,0x17,0,0);if(!wr(s,fdo,object,sizeof(object))) return NDIS_FAILURE;
        r->device_pdo=pdo;r->device_fdo=fdo;
    }
    if(!s->resources_raw && !s->child_resources) {
        /* Round 26: one builder for the function's pair (pnp_resources.c),
         * shared with the bus driver's START. */
        uint8_t partial[8+NDIS_CM_ASSIGNED*16],raw_list[20+NDIS_CM_ASSIGNED*16],translated_list[20+NDIS_CM_ASSIGNED*16];uint32_t bytes=0;
        if(s->isa) {
            if(!ndis_cm_resource_list(s->isa,raw_list,sizeof(raw_list),&bytes)) return fault(s,"ndis-resource-list");
            if(s->pcmcia) pe_put32(raw_list+4,8);
            memcpy(translated_list,raw_list,bytes);
            for(unsigned i=0;i<s->isa->count;i++) if(translated_list[20+i*16]==2) {
                uint8_t *d=translated_list+20+i*16;pe_put32(d+8,0x30u+pe_u32(d+4));
                pe_put32(d+4,27u-pe_u32(d+4));
            }
        } else {
            unsigned n=s->ops.resources(s->ops.context,partial,sizeof(partial));
            if(n<8 || n>sizeof(partial) || (n-8)%16 ||
               !ndis_pnp_function_lists(partial,n,s->bus_number,raw_list,translated_list,sizeof(raw_list),&bytes))
                return fault(s,"ndis-resource-list");
        }
        uint32_t raw=pool_alloc(s,bytes),translated=pool_alloc(s,bytes);
        if(!raw || !translated || !wr(s,raw,raw_list,bytes)) return fault(s,"ndis-device-property-pool");
        if(!wr(s,translated,translated_list,bytes)) return NDIS_FAILURE;
        s->resources_raw=raw;s->resources_translated=translated;
    }
    const uint32_t pdo=r->device_child?r->device_child:r->device_pdo;
    const uint32_t values[5]={pdo,r->device_fdo,pdo,s->resources_raw,s->resources_translated};
    for(unsigned i=0;i<5;i++) if(a[1+i] && output(s,a[1+i],values[i])) return NDIS_FAILURE;
    return 0;
}
/* fx-ndis round 32 (teams): a team member's own PDO (the PCI bus driver's)
 * and NDIS FDO above it, and the CM_RESOURCE_LISTs of its own function, as
 * NdisMGetDeviceProperty answers for each adapter of a driver (one device
 * stack per adapter). Kept for the member block's lifetime. */
static uint32_t member_property(struct ndis_services *s,struct ndis_miniport *m,const uint32_t *a)
{
    if(!m->member_pdo) {
        uint8_t object[NDIS_NT_DEVICE_OBJECT];
        uint32_t pdo=pool_alloc(s,NDIS_NT_DEVICE_OBJECT),fdo=pool_alloc(s,NDIS_NT_DEVICE_OBJECT);
        if(!pdo || !fdo) return fault(s,"ndis-device-property-pool");
        ndis_nt_device_object(object,1,0x04,0x1000,fdo);if(!wr(s,pdo,object,sizeof(object))) return NDIS_FAILURE;
        ndis_nt_device_object(object,2,0x17,0,0);if(!wr(s,fdo,object,sizeof(object))) return NDIS_FAILURE;
        m->member_pdo=pdo;m->member_fdo=fdo;
        if(s->ops.member_pdo) s->ops.member_pdo(s->ops.context,pdo);   /* round 32 (agent H): its own PCI PDO */
    }
    if(!m->member_raw) {
        uint8_t partial[128],raw_list[160],translated_list[160];uint32_t bytes=0;
        unsigned n=s->ops.resources(s->ops.context,partial,sizeof(partial));
        const uint32_t bus=s->ops.bus?s->ops.bus(s->ops.context):s->bus_number;   /* the member's own PCI bus */
        if(n<8 || n>sizeof(partial) || (n-8)%16 ||
           !ndis_pnp_function_lists(partial,n,bus,raw_list,translated_list,sizeof(raw_list),&bytes))
            return fault(s,"ndis-resource-list");
        uint32_t raw=pool_alloc(s,bytes),translated=pool_alloc(s,bytes);
        if(!raw || !translated || !wr(s,raw,raw_list,bytes)) return fault(s,"ndis-device-property-pool");
        if(!wr(s,translated,translated_list,bytes)) return NDIS_FAILURE;
        m->member_raw=raw;m->member_translated=translated;
    }
    const uint32_t values[5]={m->member_pdo,m->member_fdo,m->member_pdo,m->member_raw,m->member_translated};
    for(unsigned i=0;i<5;i++) if(a[1+i] && output(s,a[1+i],values[i])) return NDIS_FAILURE;
    return 0;
}
/* fx-ndis round 31: the component whose wrapper handle this is, or NULL. */
static struct ndis_component *component_wrapper(struct ndis_services *s,uint32_t handle)
{
    for(unsigned c=0;handle && c<s->component_count && c<NDIS_BIND_PROTOCOLS;c++) if(s->component[c].wrapper==handle) return &s->component[c];
    return 0;
}
/* fx-ndis round 31: a virtual miniport's instance ("{GUID}" of its
 * \Device\{GUID}) and the component it belongs to: the protocol whose
 * record holds that instance's key ("instance/{GUID}", written by its
 * notify object), else the first with a virtual package. */
static void virtual_instance(struct ndis_services *s,const struct ndis_miniport *m,char out[NDIS_BIND_NAME],unsigned *component)
{
    out[0]=0;*component=0;
    if(!s->upper || !s->binding) return;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(s->upper->instance[i]==m) {
        const char *name=s->binding->instance[i].name;
        if(strncmp(name,"\\Device\\",8) || strlen(name+8)>=NDIS_BIND_NAME) return;
        memcpy(out,name+8,strlen(name+8)+1);
    }
    if(!out[0]) return;
    char root[CONFIG_ROOT];config_text3(root,NDP_VIEW_INSTANCE,out,0);
    int with_virtual=-1;
    for(unsigned c=0;c<s->component_count && c<NDIS_BIND_PROTOCOLS;c++) {
        const struct ndp_manifest *pm=s->component[c].protocol;const char *rest;
        if(with_virtual<0 && s->component[c].virtual_package) with_virtual=(int)c;
        for(unsigned i=0;pm && i<pm->parameter_count;i++) {
            struct ndp_value_view v;
            if(ndp_value_at(pm,i,&v) && config_under(v.key,root,&rest)) { *component=c;return; }
        }
    }
    *component=with_virtual>=0?(unsigned)with_virtual:0;
}
/* NdisOpenProtocolConfiguration(&Status, &Handle, ProtocolSection)
 * (Microsoft; ReactOS 0.4.15 drivers/network/ndis/ndis/config.c opens the
 * named registry key): the installed view serves the package's service key,
 * named absolutely (\Registry\Machine\System\CurrentControlSet\Services\<s>)
 * or below HKLM (System\CurrentControlSet\Services\<s>), and a handle reads
 * its "service/" values. Any other key, such as the Windows 98 adapter key
 * System\CurrentControlSet\Services\Class\Net\000n that NetWlan5.sys names,
 * is not in it: NDIS_STATUS_FAILURE, as NT, which has no such key, answers. */
static uint32_t open_protocol_configuration(struct ndis_services *s,const uint32_t *a)
{
    if(s->miniport->nt->host->irql) return fault(s,"ndis-configuration-irql");
    struct config_text name;int text=config_text(s,a[2],&name);if(text<0) return NDIS_FAILURE;
    char ansi[136];size_t produced,required;
    const char *service=s->parameters?s->parameters->service:"";
    if(!text || !service[0] || ciuki_ansi_from_utf16(ciuki_system_ansi_page(),name.text,name.length,ansi,sizeof(ansi)-1,
        &produced,&required)!=CIUKI_ANSI_OK) return output(s,a[0],NDIS_FAILURE);
    ansi[produced]=0;
    const char *rest=ansi;
    static const char machine[]="\\REGISTRY\\MACHINE",services[]="SYSTEM\\CURRENTCONTROLSET\\SERVICES";
    if(ciuki_ndis_ansi_compare(rest,machine,1) && rest[sizeof(machine)-1]=='\\') rest+=sizeof(machine);
    if(!ciuki_ndis_ansi_compare(rest,services,1) || rest[sizeof(services)-1]!='\\') return output(s,a[0],NDIS_FAILURE);
    rest+=sizeof(services);
    /* Round 30 (stage (b)): a protocol installed in its own package opens
     * its own service key (Services\<protocol>): that package's "service/"
     * values (view 4). Round 31 (lead decision 2): each component's. */
    for(unsigned c=0;c<s->component_count && c<NDIS_BIND_PROTOCOLS;c++) {
        const struct ndp_manifest *own=s->component[c].protocol;
        if(!own || own==s->parameters || !own->service[0] || !ciuki_ndis_ansi_compare(rest,own->service,0)) continue;
        uint32_t handle=config_open(s,4,c,"","",0);
        if(!handle) return output(s,a[0],NDIS_RESOURCES);
        if(output(s,a[1],handle)) return NDIS_FAILURE;
        return output(s,a[0],NDIS_SUCCESS);
    }
    if(!ciuki_ndis_ansi_compare(rest,service,0)) {
        /* Round 30 (lead decision 1): the per-binding key a protocol got as
         * SystemSpecific1, Services\<protocol>\Parameters\Adapters\<adapter>,
         * for an adapter of this host (NetCfg creates the key with the
         * binding). Its values are the protocol package's "binding/<adapter>"
         * values; NdisWriteConfiguration on it persists there. Round 31: the
         * protocol named in the path selects the component; without
         * components the host package's own protocol (round 29). */
        static const char adapters[]="\\PARAMETERS\\ADAPTERS";
        int component=-1;size_t pn=0;
        for(unsigned c=0;c<s->component_count && c<NDIS_BIND_PROTOCOLS && component<0;c++) {
            const struct ndp_manifest *pm=s->component[c].protocol;    /* round 32: a slot a removal emptied has none */
            const char *protocol=pm?pm->service:"";pn=strlen(protocol);
            if(pn && ciuki_ndis_ansi_compare(rest,protocol,1) && ciuki_ndis_ansi_compare(rest+pn,adapters,1)) component=(int)c;
        }
        if(component<0 && !s->component_count && s->parameters) {
            pn=strlen(s->parameters->service);
            if(pn && ciuki_ndis_ansi_compare(rest,s->parameters->service,1) && ciuki_ndis_ansi_compare(rest+pn,adapters,1)) component=0;
        }
        if(component<0 || !s->binding) return output(s,a[0],NDIS_FAILURE);
        const char *adapter=rest+pn+sizeof(adapters);size_t an=rest[pn+sizeof(adapters)-1]=='\\'?strlen(adapter):0;
        bool nested=false;for(size_t i=0;i<an;i++) nested|=adapter[i]=='\\';
        if(!an || an>=NDIS_BIND_NAME-8 || nested) return output(s,a[0],NDIS_FAILURE);
        bool known=false;
        for(unsigned i=0;i<NDIS_BIND_ADAPTERS && !known;i++) {
            const struct ndis_bind_adapter *d=&s->binding->adapter[i];
            known=d->live && strlen(d->name)>8 && ciuki_ndis_ansi_compare(d->name+8,adapter,0);
        }
        if(!known) return output(s,a[0],NDIS_FAILURE);
        uint32_t handle=config_open(s,3,(unsigned)component,"",adapter,0);
        if(!handle) return output(s,a[0],NDIS_RESOURCES);
        if(output(s,a[1],handle)) return NDIS_FAILURE;
        return output(s,a[0],NDIS_SUCCESS);
    }
    uint32_t handle=config_open(s,1,0,"","",0);
    if(!handle) return output(s,a[0],NDIS_RESOURCES);
    if(output(s,a[1],handle)) return NDIS_FAILURE;
    return output(s,a[0],NDIS_SUCCESS);
}
/* NdisReadPcmciaAttributeMemory / NdisWritePcmciaAttributeMemory(handle,
 * offset, buffer, length): the bytes transferred (ReactOS 0.4.15
 * drivers/network/ndis/ndis/hardware.c: HalGet/SetBusDataByOffset on the
 * PCMCIAConfiguration space, which transfers nothing for an adapter that is
 * not on a PC Card socket; Windows 2000 NDIS sends IRP_MN_READ/WRITE_CONFIG
 * with PCCARD_ATTRIBUTE_MEMORY, which the PCI PDO fails the same way). */
static uint32_t attribute_memory(struct ndis_services *s,const uint32_t *a,bool write)
{
    if(a[0]!=ndis_services_adapter(s)->adapter || s->miniport->nt->host->irql>2) return fault(s,"ndis-attribute-memory");
    if(!s->ops.attribute || !a[3]) return 0;
    if(a[2]<0x10000 || a[2]>=0xc0000000u || a[3]>0xc0000000u-a[2])
        return fault(s,"ndis-attribute-memory-buffer");
    uint32_t done=0;uint8_t chunk[256];
    while(done<a[3]) {
        unsigned n=a[3]-done>sizeof(chunk)?(unsigned)sizeof(chunk):a[3]-done;
        if(a[1]>UINT32_MAX-done || (write && !rd(s,a[2]+done,chunk,n))) return write?done:fault(s,"ndis-attribute-memory");
        unsigned moved=s->ops.attribute(s->ops.context,write,a[1]+done,chunk,n);
        if(moved>n) return fault(s,"ndis-attribute-memory");
        if(!write && moved && !wr(s,a[2]+done,chunk,moved)) return 0;
        done+=moved;if(moved<n) break;
    }
    return done;
}
/* NdisOpenFile (Microsoft; ReactOS misc.c prefixes \\SystemRoot\\System32\\
 * Drivers\\ and reads the whole file at open): counted name, components
 * below the drivers directory only, whole contents in host-owned pool. */
static int file_slot(struct ndis_services *s,uint32_t handle)
{ for(unsigned i=0;i<NDIS_FILES;i++) if(s->file[i].handle && s->file[i].handle==handle) return (int)i;return -1; }
static bool file_name(const uint16_t *text,unsigned units,char *out,unsigned capacity)
{
    unsigned component=0;
    if(!units || units>=capacity) return false;
    for(unsigned i=0;i<=units;i++) {
        unsigned c=i<units?text[i]:'\\';
        if(c=='\\') {
            if(!component || (component==1 && out[i-1]=='.') || (component==2 && out[i-1]=='.' && out[i-2]=='.')) return false;
            component=0;
        } else {
            if(c<0x20 || c>0x7e || c=='/' || c==':' || c=='*' || c=='?' || c=='"' || c=='<' || c=='>' || c=='|' ||
               ++component>63) return false;
        }
        if(i<units) out[i]=(char)c;
    }
    out[units]=0;return true;
}
static uint32_t open_file(struct ndis_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->miniport->nt;struct ndis_nt_string text;uint16_t units[200];char name[201];
    if(r->host->irql) return fault(s,"ndis-file-irql");
    if(!rd(s,a[3],&text,8) || (text.length&1) || text.length>text.maximum ||
       (text.length && text.length<=sizeof(units) && !rd(s,text.buffer,units,text.length))) return fault(s,"ndis-file-name");
    uint32_t status=NDIS_FILE_NOT_FOUND,handle=0,size=0;
    unsigned slot=0;while(slot<NDIS_FILES && s->file[slot].handle) slot++;
    if(text.length>sizeof(units) || !file_name(units,text.length/2,name,sizeof(name)) || !s->ops.file) status=NDIS_FILE_NOT_FOUND;
    else if(slot==NDIS_FILES) status=NDIS_RESOURCES;
    else {
        int e=s->ops.file(s->ops.context,name,0,NULL,0,&size);
        if(e) status=e==-ENOENT?NDIS_FILE_NOT_FOUND:NDIS_ERROR_READING_FILE;
        else if(!size) status=NDIS_ERROR_READING_FILE;
        else if(size>NDIS_FILE_LIMIT) status=NDIS_RESOURCES;
        else {
            uint32_t buffer=ndis_nt_host_pool(r,size,0x6946644e),id=buffer?ndis_nt_host_pool(r,8,0x6846644e):0;
            status=id?NDIS_SUCCESS:NDIS_RESOURCES;
            uint8_t chunk[256];
            for(uint32_t at=0;!status && at<size;) {
                uint32_t n=size-at>sizeof(chunk)?(uint32_t)sizeof(chunk):size-at,again=0;
                if(s->ops.file(s->ops.context,name,at,chunk,n,&again) || again!=size) status=NDIS_ERROR_READING_FILE;
                else if(!wr(s,buffer+at,chunk,n)) return NDIS_FAILURE;
                at+=n;
            }
            if(status) { if(buffer) ndis_nt_host_free(r,buffer);if(id) ndis_nt_host_free(r,id);size=0; }
            else { s->file[slot].handle=handle=id;s->file[slot].buffer=buffer;s->file[slot].bytes=size;s->file[slot].mapped=false; }
        }
    }
    if(output(s,a[1],handle) || output(s,a[2],status?0:size)) return NDIS_FAILURE;
    return output(s,a[0],status);
}
int ndis_services_child_resources(struct ndis_services *s,uint32_t raw,uint32_t translated,uint32_t bytes)
{
    if(!s || bytes>NDIS_PNP_LIST_BYTES || (bytes && (!raw || !translated))) return 0;
    if(bytes) {
        uint8_t list[NDIS_PNP_LIST_BYTES];uint32_t size=0;
        if(!rd(s,raw,list,bytes) || !ndis_pnp_cm_valid(list,bytes,&size) || size!=bytes) return 0;
    }
    s->child_resources=true;s->child_bytes=bytes;
    s->resources_raw=bytes?raw:0;s->resources_translated=bytes?translated:0;return 1;
}
/* fx-ndis round 29: the protocol and NdisIM calls (binding.c). Status
 * outputs are written by the engine. Without an engine the calls refuse
 * honestly: no adapter is offered to protocols in such a host. */
static uint32_t binding_service(struct ndis_services *s,uint32_t op,const uint32_t *a)
{
    struct ndis_binding *e=s->binding;
    bool vxd=op>=NDIS_OP_CiukiVxdNdisRegisterProtocol && op<=NDIS_OP_CiukiVxdNdisRequest;
    if(vxd) {
        static const uint32_t mapped[]={NDIS_OP_NdisRegisterProtocol,NDIS_OP_NdisDeregisterProtocol,
            NDIS_OP_NdisOpenAdapter,NDIS_OP_NdisCloseAdapter,NDIS_OP_NdisSend,NDIS_OP_NdisTransferData,
            NDIS_OP_NdisReset,NDIS_OP_NdisRequest};
        op=mapped[op-NDIS_OP_CiukiVxdNdisRegisterProtocol];
    }
    if(op==NDIS_OP_CiukiOpenSend || op==NDIS_OP_CiukiOpenSendPackets || op==NDIS_OP_CiukiOpenTransferData ||
       op==NDIS_OP_CiukiOpenReset || op==NDIS_OP_CiukiOpenRequest) {
        if(!e) return fault(s,"ndis-open-handler-without-binding");   /* no open block can exist */
    }
    if(!e) {
        switch(op) {
        case NDIS_OP_NdisRegisterProtocol:output(s,a[1],0);return output(s,a[0],NDIS_NOT_SUPPORTED),0;
        case NDIS_OP_NdisOpenAdapter:output(s,a[1],NDIS_FAILURE);return output(s,a[0],0xc0010006u),0;  /* ADAPTER_NOT_FOUND */
        case NDIS_OP_NdisDeregisterProtocol:case NDIS_OP_NdisCloseAdapter:case NDIS_OP_NdisRequest:case NDIS_OP_NdisReset:
        case NDIS_OP_NdisSend:case NDIS_OP_NdisTransferData:
            return output(s,a[0],NDIS_FAILURE),0;
        case NDIS_OP_NdisIMRegisterLayeredMiniport:output(s,a[3],0);return NDIS_NOT_SUPPORTED;
        case NDIS_OP_NdisIMInitializeDeviceInstanceEx:case NDIS_OP_NdisIMDeInitializeDeviceInstance:
        case NDIS_OP_NdisIMCancelInitializeDeviceInstance:case NDIS_OP_NdisIMNotifyPnPEvent:return NDIS_FAILURE;
        default:return 0;
        }
    }
    uint32_t status;
    switch(op) {
    case NDIS_OP_NdisRegisterProtocol: {
        /* Round 32: the registration belongs to the DriverEntry running
         * (a component's, else the host's own image), whose unload later
         * calls its ProtocolUnload (binding.h ndis_bind_owner_*). */
        uint32_t r=vxd?ndis_bind_vxd_register_protocol(e,a[0],a[1],a[2],a[3]):ndis_bind_register_protocol(e,a[0],a[1],a[2],a[3]),handle=0;
        if(s->component_entry && e->live && a[1] && rd(s,a[1],&handle,4) && handle)
            (void)ndis_bind_protocol_owner(e,handle,s->component_entry);
        return r;
    }
    case NDIS_OP_NdisDeregisterProtocol:return ndis_bind_deregister_protocol(e,a[0],a[1]);
    case NDIS_OP_NdisOpenAdapter:return ndis_bind_open_adapter(e,a);
    case NDIS_OP_NdisCloseAdapter:return ndis_bind_close_adapter(e,a[0],a[1]);
    case NDIS_OP_NdisCompleteBindAdapter:return ndis_bind_complete_bind(e,a[0],a[1],a[2]);
    case NDIS_OP_NdisCompleteUnbindAdapter:return ndis_bind_complete_unbind(e,a[0],a[1]);
    case NDIS_OP_NdisCompletePnPEvent:return ndis_bind_complete_pnp(e,a[0],a[1],a[2]);
    case NDIS_OP_NdisRequest:(void)ndis_bind_request_service(e,a[0],a[1],a[2]);return 0;
    case NDIS_OP_NdisReset:(void)ndis_bind_reset_service(e,a[0],a[1]);return 0;
    case NDIS_OP_CiukiOpenRequest:return ndis_bind_request_service(e,0,a[0],a[1]);
    case NDIS_OP_CiukiOpenReset:return ndis_bind_reset_service(e,0,a[0]);
    case NDIS_OP_NdisSend:status=ndis_bind_send(e,a[1],a[2]);return output(s,a[0],status),0;
    case NDIS_OP_CiukiOpenSend:return ndis_bind_send(e,a[0],a[1]);
    case NDIS_OP_NdisSendPackets:case NDIS_OP_CiukiOpenSendPackets:return ndis_bind_send_packets(e,a[0],a[1],a[2]);
    case NDIS_OP_NdisTransferData: {
        /* Status, NdisBindingHandle, MacReceiveContext, ByteOffset,
         * BytesToTransfer, Packet, BytesTransferred. */
        const uint32_t t[6]={a[1],a[2],a[3],a[4],a[5],a[6]};
        status=ndis_bind_transfer(e,t);return output(s,a[0],status),0;
    }
    case NDIS_OP_CiukiOpenTransferData:return ndis_bind_transfer(e,a);
    case NDIS_OP_NdisReturnPackets:return ndis_bind_return_packets(e,a[0],a[1]);
    case NDIS_OP_NdisGetReceivedPacket:return ndis_bind_get_received_packet(e,a[0],a[1]);
    case NDIS_OP_NdisReEnumerateProtocolBindings:return ndis_bind_reenumerate(e,a[0]);
    case NDIS_OP_NdisIMRegisterLayeredMiniport: {
        uint32_t r=ndis_bind_im_register(e,a[0],a[1],a[2],a[3]),handle=0;
        if(!r && s->component_entry && e->live && a[3] && rd(s,a[3],&handle,4) && handle)
            (void)ndis_bind_im_owner(e,handle,s->component_entry);       /* round 32: as NdisRegisterProtocol */
        return r;
    }
    case NDIS_OP_NdisIMDeregisterLayeredMiniport:return ndis_bind_im_deregister(e,a[0]);
    case NDIS_OP_NdisIMAssociateMiniport:return ndis_bind_im_associate(e,a[0],a[1]);
    case NDIS_OP_NdisIMInitializeDeviceInstanceEx:return ndis_bind_im_initialize(e,a[0],a[1],a[2]);
    case NDIS_OP_NdisIMDeInitializeDeviceInstance:return ndis_bind_im_deinitialize(e,a[0]);
    case NDIS_OP_NdisIMCancelInitializeDeviceInstance:return ndis_bind_im_cancel(e,a[0],a[1]);
    case NDIS_OP_NdisIMGetDeviceContext:return ndis_bind_im_device_context(e,a[0]);
    case NDIS_OP_NdisIMGetBindingContext:return ndis_bind_im_binding_context(e,a[0]);
    case NDIS_OP_NdisIMNotifyPnPEvent:return ndis_bind_im_notify_pnp(e,a[0],a[1]);
    default:return fault(s,"ndis-binding-service");
    }
}
static uint32_t service_call(struct ndis_services *s,uint32_t op,uint32_t arguments);
static uint32_t system_dma(struct ndis_services *,uint32_t,const uint32_t *);
/* Windows 9x primitives retain their own packet/buffer and ANSI layouts.
 * NT services are reused only after explicit conversion of their inputs. */
static uint32_t vxd_basic(struct ndis_services *s,uint32_t op,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    if(!s->fullmac) return fault(s,"ndis-fullmac-host-absent");
    switch(op) {
    case NDIS_OP_CiukiVxdNdisAllocateDmaChannel: {
        /* Original1:3620: status, handle, adapter, packed19-byte DMA
         * description, maximum length. DWORDs begin at3,7,11,15. */
        uint8_t raw[19];uint32_t status=NDIS_RESOURCES,handle=0;
        if(r->host->irql || !a[0] || !a[1] || !ndis_fullmac_has_adapter(s->fullmac,a[2])) return fault(s,"ndis-vxd-dma-adapter");
        if(!rd(s,a[3],raw,sizeof(raw)) || output(s,a[1],0)) return NDIS_FAILURE;
        struct ndis_sysdma_description q={.demand=raw[0],.auto_initialize=raw[1],.channel_specified=raw[2],
            .width=pe_u32(raw+3),.speed=pe_u32(raw+7),.port=pe_u32(raw+11),.channel=pe_u32(raw+15)};
        if(!q.channel_specified) q.channel=s->fullmac->ops.service?s->fullmac->ops.service(s->fullmac->ops.context,0x4a,a+2,1):UINT32_MAX;
        if(s->sysdma) {
            handle=ndis_nt_host_pool(r,16,0x616d444eu);
            if(handle) {
                unsigned index;status=ndis_sysdma_register(s->sysdma,&q,a[4],handle,&index);
                if(status) { ndis_nt_host_free(r,handle);handle=0; }
                else { uint32_t block[4]={q.channel,0x616d444eu,a[2],0};
                    if(!wr(s,handle,block,16)) return NDIS_FAILURE; }
            }
        }
        if(output(s,a[1],handle)) return NDIS_FAILURE;return output(s,a[0],status);
    }
    case NDIS_OP_CiukiVxdNdisFreeDmaChannel:return system_dma(s,NDIS_OP_NdisMDeregisterDmaChannel,a);
    case NDIS_OP_CiukiVxdNdisSetupDmaTransfer:case NDIS_OP_CiukiVxdNdisCompleteDmaTransfer: {
        s->vxd_call=true;uint32_t status=system_dma(s,op==NDIS_OP_CiukiVxdNdisSetupDmaTransfer?NDIS_OP_NdisSetupDmaTransfer:NDIS_OP_NdisCompleteDmaTransfer,a);
        s->vxd_call=false;return status;
    }
    case NDIS_OP_CiukiVxdNdisOpenFile: {
        /* Original 4:9F8D copies Length ANSI bytes from the counted name;
         * its five args carry a 32-bit physical limit. The existing file
         * provider is package-owned; convert only the actual string ABI. */
        struct ndis_nt_string text;uint8_t ansi[200];uint16_t wide[200];
        if(!rd(s,a[3],&text,8) || text.length>text.maximum || text.length>sizeof(ansi) ||
            (text.length && !rd(s,text.buffer,ansi,text.length))) return fault(s,"ndis-vxd-file-name");
        for(unsigned i=0;i<text.length;i++) wide[i]=ansi[i]<128?ansi[i]:ciuki_ansi_1252[ansi[i]-128];
        uint32_t scratch=pool_alloc(s,8u+2u*text.length);if(!scratch) return output(s,a[0],NDIS_RESOURCES);
        struct ndis_nt_string name={(uint16_t)(2u*text.length),(uint16_t)(2u*text.length),scratch+8};
        uint32_t args[6]={a[0],a[1],a[2],scratch,a[4],0};
        if(!wr(s,scratch,&name,8) || (text.length && !wr(s,scratch+8,wide,2u*text.length))) return NDIS_FAILURE;
        uint32_t status=open_file(s,args);if(!ndis_nt_free(r,scratch)) return fault(s,"ndis-vxd-file-scratch");return status;
    }
    case NDIS_OP_CiukiVxdNdisReadEisaSlotInformation:case NDIS_OP_CiukiVxdNdisReadMcaPosInformation:
        /* Original A900/A9C0: four args, ret16. There is no EISA or MCA
         * bus provider in the assigned PCI/ISA profiles. Microsoft specifies
         * FAILURE for non-EISA AdapterType, not a synthetic empty slot. */
        return output(s,a[0],NDIS_FAILURE);
    case NDIS_OP_CiukiVxdNdisRegisterAdapterShutdownHandler:case NDIS_OP_CiukiVxdNdisDeregisterAdapterShutdownHandler: {
        uint16_t number=op==NDIS_OP_CiukiVxdNdisRegisterAdapterShutdownHandler?0x43:0x47;
        return s->fullmac->ops.service?s->fullmac->ops.service(s->fullmac->ops.context,number,a,number==0x43?3:1):NDIS_FAILURE;
    }
    case NDIS_OP_CiukiVxdNdisGetBufferPhysicalAddress: {
        /* Original object1:2F60 returns page-sized {physical32,bytes}
         * units, not NT's 64-bit PHYSICAL_ADDRESS_UNIT. Every exposed byte
         * must lie in an owned pinned pool allocation. Validate the entire
         * input before publishing a segment or count. */
        uint32_t b[4],pages=0;
        if(!a[2]) return fault(s,"ndis-vxd-physical-count");
        if(!a[0]) return output(s,a[2],0);
        if(!rd(s,a[0],b,16) || b[3]>UINT32_MAX-b[1]) return fault(s,"ndis-vxd-physical-buffer");
        if(b[3]) pages=((b[1]&4095u)+(uint64_t)b[3]+4095u)/4096u;
        if(pages && (!a[1] || pages>(UINT32_MAX-a[1])/8u)) return fault(s,"ndis-vxd-physical-array");
        for(unsigned pass=0;pass<2;pass++) {
            uint32_t at=b[1],left=b[3];
            for(uint32_t i=0;i<pages;i++) {
                uint32_t bytes=4096u-(at&4095u),physical;
                if(bytes>left) bytes=left;
                if(!ndis_nt_pool_physical(r,at,bytes,&physical,0)) return fault(s,"ndis-vxd-physical-owner");
                if(pass) { uint32_t unit[2]={physical,bytes};if(!wr(s,a[1]+i*8u,unit,8)) return NDIS_FAILURE; }
                at+=bytes;left-=bytes;
            }
        }
        return output(s,a[2],pages);
    }
    case NDIS_OP_CiukiVxdNdisAllocateSharedMemory: {
        uint32_t at=0,physical[2]={0,0};
        if(!a[3] || !a[4]) return fault(s,"ndis-vxd-shared-output");
        if(ndis_fullmac_has_adapter(s->fullmac,a[0]) && !shared_allocate(s,a[1],a[2],&at,physical,a[0])) return NDIS_FAILURE;
        return output(s,a[3],at) || output(s,a[4],physical[0])?NDIS_FAILURE:0;
    }
    case NDIS_OP_CiukiVxdNdisFreeSharedMemory:
        for(unsigned i=0;i<16;i++) if(s->shared[i].live && s->shared[i].address==a[3]) {
            if(!ndis_fullmac_has_adapter(s->fullmac,a[0]) || a[0]!=s->shared[i].owner || a[1]!=s->shared[i].bytes ||
                ((a[2]&255)!=0)!=s->shared[i].cached || a[4]!=s->shared[i].physical || !mm_unpin ||
                mm_unpin(&s->shared[i].pin,s->miniport->generation) || !ndis_nt_free(r,a[3])) return fault(s,"ndis-vxd-shared-free");
            s->shared[i].live=false;return 0;
        }
        return fault(s,"ndis-vxd-shared-foreign");
    case NDIS_OP_CiukiVxdNdisAllocateBuffer: {
        int p=pool_index(s,a[2],false);unsigned i=0;while(i<64 && s->object[i].live) i++;
        uint32_t at=0;
        if(p>=0 && i<64 && s->pool[p].used<s->pool[p].maximum && a[4]<=UINT32_MAX-a[3]) at=pool_alloc(s,16);
        if(at) {
            uint32_t raw[4]={0,a[3],a[2],a[4]};if(!wr(s,at,raw,16)) { (void)ndis_nt_free(r,at);return NDIS_FAILURE; }
            s->object[i].address=at;s->object[i].pool=a[2];s->object[i].base=a[3];s->object[i].bytes=a[4];
            s->object[i].packet=false;s->object[i].vxd=true;s->object[i].live=true;s->pool[p].used++;
        }
        if(output(s,a[1],at)) return NDIS_FAILURE;return output(s,a[0],at?NDIS_SUCCESS:NDIS_RESOURCES);
    }
    case NDIS_OP_CiukiVxdNdisFreeBuffer: {
        int i=object_index(s,a[0],false);if(i<0 || !s->object[i].vxd) return fault(s,"ndis-vxd-buffer-owned");
        int p=pool_index(s,s->object[i].pool,false);
        if(p<0 || !s->pool[p].used || !ndis_nt_free(r,a[0])) return fault(s,"ndis-vxd-buffer-free");
        s->object[i].live=false;s->pool[p].used--;return 0;
    }
    case NDIS_OP_CiukiVxdNdisCopyFromPacketToPacket:case NDIS_OP_CiukiVxdNdisGetFirstBufferFromPacket: {
        s->vxd_call=true;uint32_t answer=op==NDIS_OP_CiukiVxdNdisCopyFromPacketToPacket?packet_copy(s,a):first_buffer(s,a);s->vxd_call=false;return answer;
    }
    case NDIS_OP_CiukiVxdNdisQueryBufferOffset: {
        uint32_t raw[4];if(!rd(s,a[0],raw,16)) return NDIS_FAILURE;
        if(output(s,a[1],raw[1]&4095u)) return NDIS_FAILURE;return output(s,a[2],raw[3]);
    }
    case NDIS_OP_CiukiVxdNdisChainBufferAtFront:case NDIS_OP_CiukiVxdNdisChainBufferAtBack:
    case NDIS_OP_CiukiVxdNdisUnchainBufferAtFront:case NDIS_OP_CiukiVxdNdisUnchainBufferAtBack: {
        uint32_t packet[8];if(!rd(s,a[0],packet,32)) return NDIS_FAILURE;
        bool chain=op==NDIS_OP_CiukiVxdNdisChainBufferAtFront || op==NDIS_OP_CiukiVxdNdisChainBufferAtBack;
        bool front=op==NDIS_OP_CiukiVxdNdisChainBufferAtFront || op==NDIS_OP_CiukiVxdNdisUnchainBufferAtFront;
        uint32_t current=chain?a[1]:packet[2],previous=0,last=0,slow=current,fast=current;
        while(current) {
            uint32_t next;if(!rd(s,current,&next,4)) return NDIS_FAILURE;
            previous=last;last=current;current=next;
            if(slow && !rd(s,slow,&slow,4)) return NDIS_FAILURE;
            for(unsigned k=0;k<2 && fast;k++) if(!rd(s,fast,&fast,4)) return NDIS_FAILURE;
            if(slow && slow==fast) return fault(s,"ndis-vxd-buffer-cycle");
        }
        uint32_t detached=0,zero=0;
        if(chain && last) {
            if(front) { if(!wr(s,last,&packet[2],4)) return NDIS_FAILURE;if(!packet[2]) packet[3]=last;packet[2]=a[1]; }
            else { if(packet[3] && !wr(s,packet[3],&a[1],4)) return NDIS_FAILURE;if(!packet[2]) packet[2]=a[1];packet[3]=last; }
        } else if(!chain && last) {
            if(front) { detached=packet[2];if(!rd(s,detached,&packet[2],4) || !wr(s,detached,&zero,4)) return NDIS_FAILURE;if(!packet[2]) packet[3]=0; }
            else { detached=last;if(previous) { if(!wr(s,previous,&zero,4)) return NDIS_FAILURE;packet[3]=previous; }else packet[2]=packet[3]=0; }
        }
        uint8_t invalid=0;
        if(!wr(s,a[0]+8,packet+2,8) || !wr(s,a[0]+28,&invalid,1)) return NDIS_FAILURE;
        return chain?0:output(s,a[1],detached);
    }
    case NDIS_OP_CiukiVxdNdisService0056: {
        /* Original NDIS.VXD 004:9760, cdecl7: status, configuration,
         * buffer, CONFIGMG type, capacity, written, needed. Both counts are
         * zero even after its internal enumeration. Raw Win9x CONFIGMG
         * blobs are not NT CM_RESOURCE_LISTs: do not fabricate their
         * unverified count/type/flag bytes from the NT representation. */
        if(output(s,a[5],0) || output(s,a[6],0)) return NDIS_FAILURE;
        if(a[1]!=s->miniport->config) return output(s,a[0],NDIS_FAILURE);
        uint32_t status=ndis_fullmac_platform_service(s->fullmac,0x56,a,7);
        return output(s,a[0],status);
    }
    case NDIS_OP_CiukiVxdNdisEqualString: {
        struct ndis_nt_string x,y;
        if(!rd(s,a[0],&x,8) || !rd(s,a[1],&y,8)) return NDIS_FAILURE;
        /* Original NDIS.VXD 004:0510 compares NUL-terminated ANSI buffers;
         * it ignores the descriptor counts and folds ASCII a..z only. */
        for(uint32_t i=0;;i++) {
            uint8_t u,v;
            if(i>UINT32_MAX-x.buffer || i>UINT32_MAX-y.buffer || !rd(s,x.buffer+i,&u,1) || !rd(s,y.buffer+i,&v,1)) return 0;
            if(a[2]&255u) { if(u>='a' && u<='z') u-=32;if(v>='a' && v<='z') v-=32; }
            if(u!=v) return 0;if(!u) return 1;
        }
    }
    case NDIS_OP_CiukiVxdNdisWriteErrorLogEntry: {
        /* The Win9x entry is cdecl, with DWORD varargs after NumberOfValues.
         * Validate and log in chunks; no driver-controlled kernel VLA. */
        if(arguments>UINT32_MAX-12u || a[2]>(UINT32_MAX-arguments-12u)/4u) return fault(s,"ndis-vxd-log-range");
        if(!s->fullmac || !ndis_fullmac_has_adapter(s->fullmac,a[0])) return fault(s,"ndis-vxd-log-adapter");
        uint32_t values[16];
        if(!a[2]) s->ops.log(s->ops.context,a[1],values,0);
        for(uint32_t done=0;done<a[2];) {
            unsigned count=a[2]-done>16u?16u:a[2]-done;
            if(!rd(s,arguments+12u+4u*done,values,4u*count)) return NDIS_FAILURE;
            s->ops.log(s->ops.context,a[1],values,count);done+=count;
        }
        return 0;
    }
    case NDIS_OP_CiukiVxdNdisMapIoSpace: {
        if(!s->fullmac || !ndis_fullmac_has_adapter(s->fullmac,a[2])) return fault(s,"ndis-vxd-map-adapter");
        uint32_t va=a[4] && a[4]-1u<=UINT32_MAX-a[3]?s->ops.mmio(s->ops.context,a[3],a[4],false):0;
        if(output(s,a[1],va)) return NDIS_FAILURE;
        return output(s,a[0],va?NDIS_SUCCESS:NDIS_FAILURE);
    }
    case NDIS_OP_CiukiVxdNdisOpenConfiguration: {
        uint32_t h=a[2]==s->miniport->config?config_open(s,0,0,"","",0):0;
        output(s,a[1],h);return output(s,a[0],h?NDIS_SUCCESS:NDIS_FAILURE);
    }
    case NDIS_OP_CiukiVxdNdisReadConfiguration: {
        struct ndis_nt_string text;if(!rd(s,a[3],&text,8) || text.length>text.maximum) return fault(s,"ndis-vxd-config-string");
        if(text.length>32766) return output(s,a[0],NDIS_FAILURE);
        uint32_t copy=pool_alloc(s,8u+2u*text.length+2u);if(!copy) return output(s,a[0],NDIS_RESOURCES);
        struct ndis_nt_string unicode={text.length*2u,text.length*2u+2u,copy+8u};
        if(!wr(s,copy,&unicode,8)) { (void)ndis_nt_free(r,copy);return NDIS_FAILURE; }
        for(unsigned i=0;i<text.length;i++) {
            uint8_t c;if(!rd(s,text.buffer+i,&c,1)) { (void)ndis_nt_free(r,copy);return NDIS_FAILURE; }
            uint16_t u=c<128?c:ciuki_ansi_1252[c-128];
            if(!wr(s,copy+8u+2u*i,&u,2)) { (void)ndis_nt_free(r,copy);return NDIS_FAILURE; }
        }
        uint32_t args[5]={a[0],a[1],a[2],copy,a[4]};uint32_t answer=read_configuration(s,args);
        (void)ndis_nt_free(r,copy);
        uint32_t result_status,parameter,header[3];
        if(answer || !rd(s,a[0],&result_status,4) || result_status) return answer;
        if(!rd(s,a[1],&parameter,4) || !rd(s,parameter,header,12)) return NDIS_FAILURE;
        if(header[0]==2 || header[0]==3) {
            unsigned bytes=header[1]&65535u;if(bytes&1) return fault(s,"ndis-vxd-config-value");
            for(unsigned i=0;i<bytes/2;i++) {
                uint16_t u;if(!rd(s,header[2]+2u*i,&u,2)) return NDIS_FAILURE;
                int c=ciuki_ansi_byte(ciuki_system_ansi_page(),u);
                if(c<0) return output(s,a[0],NDIS_FAILURE);
                uint8_t b=(uint8_t)c;if(!wr(s,header[2]+i,&b,1)) return NDIS_FAILURE;
            }
            unsigned ansi=bytes/2;header[1]=ansi|(ansi<<16);
            if(!wr(s,parameter,header,12)) return NDIS_FAILURE;
        }
        return answer;
    }
    case NDIS_OP_CiukiVxdNdisAllocateMemory: {
        if(!a[1] || (a[2]&~3u)) { output(s,a[0],0);return NDIS_FAILURE; }
        uint32_t p=pool_alloc(s,a[1]),physical=0;
        if(p && (!ndis_nt_pool_physical(r,p,a[1],&physical,0) || (uint64_t)physical+a[1]-1u>a[3])) {
            (void)ndis_nt_free(r,p);p=0;
        }
        output(s,a[0],p);return p?NDIS_SUCCESS:NDIS_RESOURCES;
    }
    case NDIS_OP_CiukiVxdNdisReinitializePacket: {
        uint32_t zero=0;uint8_t invalid=0;
        return wr(s,a[0]+8,&zero,4) && wr(s,a[0]+28,&invalid,1)?0:NDIS_FAILURE;
    }
    case NDIS_OP_CiukiVxdNdisQueryPacket: {
        uint32_t p[8];if(!rd(s,a[0],p,sizeof(p))) return NDIS_FAILURE;
        uint32_t at=p[2],slow=at,fast=at,total=0,count=0,pages=0;
        while(at) {
            uint32_t b[4];if(!rd(s,at,b,sizeof(b)) || b[3]>UINT32_MAX-total || b[3]>UINT32_MAX-b[1]) return fault(s,"ndis-vxd-buffer-range");
            uint64_t span=b[3]?((uint64_t)(b[1]&4095u)+b[3]+4095u)/4096u:1u;
            if(span>UINT32_MAX-pages || count==UINT32_MAX) return fault(s,"ndis-vxd-packet-counts");
            total+=b[3];pages+=(uint32_t)span;count++;at=b[0];
            if(slow && !rd(s,slow,&slow,4)) return NDIS_FAILURE;
            for(unsigned k=0;k<2 && fast;k++) if(!rd(s,fast,&fast,4)) return NDIS_FAILURE;
            if(slow && slow==fast) return fault(s,"ndis-vxd-buffer-cycle");
        }
        p[0]=pages;p[1]=total;p[5]=count;
        uint8_t valid=1;
        if(!wr(s,a[0],p,24) || !wr(s,a[0]+28,&valid,1)) return NDIS_FAILURE;
        if(a[1] && output(s,a[1],pages)) return NDIS_FAILURE;
        if(a[2] && output(s,a[2],count)) return NDIS_FAILURE;
        if(a[3] && output(s,a[3],p[2])) return NDIS_FAILURE;
        return a[4]?output(s,a[4],total):0;
    }
    case NDIS_OP_CiukiVxdNdisQueryBuffer: {
        uint32_t b[4];if(!rd(s,a[0],b,sizeof(b))) return NDIS_FAILURE;
        if(a[1] && output(s,a[1],b[1])) return NDIS_FAILURE;
        return output(s,a[2],b[3]);
    }
    case NDIS_OP_CiukiVxdNdisGetNextBuffer: {
        uint32_t next=0;if(a[0] && !rd(s,a[0],&next,4)) return NDIS_FAILURE;
        return output(s,a[1],next);
    }
    default: {
        uint16_t number=op==NDIS_OP_CiukiVxdNdisSetTimer?0x0c:op==NDIS_OP_CiukiVxdNdisCancelTimer?0x0d:
            op==NDIS_OP_CiukiVxdNdisStallExecution?0x0e:op==NDIS_OP_CiukiVxdNdisInitializeInterrupt?0x0f:
            op==NDIS_OP_CiukiVxdNdisRemoveInterrupt?0x10:0x11;
        return ndis_fullmac_platform_service(s->fullmac,number,a,specs[op].argc);
    }
    }
}
/* fx-ndis round 32 (teams): the adapter a call names is the hardware
 * context of that call only (a later operation outside a service call, such
 * as the bus driver's resource query, addresses the host's first adapter). */
/* ---- fx-ndis round 32 (agent G): system DMA (sysdma.h) and the NDIS 4.0
 * intermediate-driver context switch. ---- */
/* The miniport an adapter handle names: the host's own, or a virtual or
 * team miniport (upper.h); NULL for none. */
static struct ndis_miniport *named_adapter(struct ndis_services *s,uint32_t handle)
{
    if(handle && s->miniport && handle==s->miniport->adapter) return s->miniport;
    return s->upper && handle?ndis_upper_miniport(s->upper,handle,false):0;
}
/* A transfer's buffer: an MDL the host made (NdisAllocateBuffer), whose
 * [offset, offset+length) lies in it; its mapped address in *va. 0: not
 * the host's (a contained fault), -1: outside the buffer. */
static int dma_buffer(struct ndis_services *s,uint32_t mdl,uint32_t offset,uint32_t length,uint32_t *va)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    if(s->vxd_call) {
        uint32_t b[4],physical;
        if(!rd(s,mdl,b,16) || b[3]>UINT32_MAX-b[1] ||
            (b[3] && !ndis_nt_pool_physical(r,b[1],b[3],&physical,0))) { fault(s,"ndis-vxd-dma-buffer");return 0; }
        if(offset>b[3] || length>b[3]-offset) return -1;
        *va=b[1]+offset;return 1;
    }
    unsigned i=0;while(i<NDIS_NT_OBJECTS && (!r->mdl[i].live || r->mdl[i].address!=mdl)) i++;
    struct ndis_nt_mdl32 b;
    if(i==NDIS_NT_OBJECTS || !rd(s,mdl,&b,sizeof(b)) || b.bytes>r->mdl[i].bytes || b.mapped!=r->mdl[i].buffer) {
        fault(s,"ndis-dma-buffer-owned");return 0;
    }
    if(offset>b.bytes || length>b.bytes-offset) return -1;
    *va=b.mapped+offset;return 1;
}
#define NDIS_EVENT_RESOURCE_CONFLICT 0xc000138cu       /* netevent.h EVENT_NDIS_RESOURCE_CONFLICT */
static uint32_t system_dma(struct ndis_services *s,uint32_t op,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    if(r->host->irql>2) return fault(s,"ndis-dma-irql");
    switch(op) {
    case NDIS_OP_NdisMRegisterDmaChannel: {
        /* MiniportDmaHandle, MiniportAdapterHandle, DmaChannel (ignored:
         * Microsoft; ReactOS takes DmaDescription->DmaChannel),
         * Dma32BitAddresses, DmaDescription, MaximumLength. PASSIVE_LEVEL. */
        if(r->host->irql || !a[0] || !a[4] || !named_adapter(s,a[1])) return fault(s,"ndis-dma-register-arguments");
        struct ndis_sysdma_description q;
        if(output(s,a[0],0) || !rd(s,a[4],&q,sizeof(q))) return NDIS_FAILURE;
        if(!s->sysdma) return NDIS_RESOURCES;
        const uint32_t handle=ndis_nt_host_pool(r,16,0x616d444eu);          /* 'NDma' */
        if(!live(s)) return NDIS_FAILURE;
        if(!handle) return NDIS_RESOURCES;
        unsigned index;const uint32_t status=ndis_sysdma_register(s->sysdma,&q,a[5],handle,&index);
        if(status) {
            ndis_nt_host_free(r,handle);
            if(status==NDIS_SYSDMA_RESOURCE_CONFLICT && s->ops.log) { const uint32_t v[1]={q.channel};s->ops.log(s->ops.context,NDIS_EVENT_RESOURCE_CONFLICT,v,1); }
            return status;
        }
        const uint32_t block[4]={0x616d444eu,q.channel,a[1],0};
        if(!wr(s,handle,block,sizeof(block)) || output(s,a[0],handle)) { ndis_sysdma_deregister(s->sysdma,index);return NDIS_FAILURE; }
        return NDIS_SUCCESS;
    }
    case NDIS_OP_NdisMDeregisterDmaChannel: {
        const int i=ndis_sysdma_find(s->sysdma,a[0]);
        if(i<0 || r->host->irql) return fault(s,"ndis-dma-handle");
        ndis_sysdma_deregister(s->sysdma,(unsigned)i);ndis_nt_host_free(r,a[0]);return 0;
    }
    case NDIS_OP_NdisSetupDmaTransfer:case NDIS_OP_NdisCompleteDmaTransfer: {
        /* Status, MiniportDmaHandle, Buffer, Offset, Length, WriteToDevice. */
        const int i=ndis_sysdma_find(s->sysdma,a[1]);
        if(i<0 || !a[0]) return fault(s,"ndis-dma-handle");
        const bool write=(a[5]&255u)!=0;uint32_t va=0;
        const int in=dma_buffer(s,a[2],a[3],a[4],&va);
        if(!in) return NDIS_FAILURE;
        struct ndis_sysdma_channel *k=&s->sysdma->channel[i];
        if(op==NDIS_OP_NdisSetupDmaTransfer) {
            if(in<0 || k->busy || !a[4] || a[4]>k->bytes) return output(s,a[0],NDIS_RESOURCES);
            /* IoMapTransfer through the map buffer: outbound data in first. */
            if(write && !rd(s,va,k->buffer,a[4])) return NDIS_FAILURE;
            return output(s,a[0],ndis_sysdma_setup(s->sysdma,(unsigned)i,a[2],a[3],a[4],write));
        }
        uint32_t copy=0;const uint32_t status=ndis_sysdma_complete(s->sysdma,(unsigned)i,a[2],a[3],a[4],write,&copy);
        /* IoFlushAdapterBuffers: inbound data out of the map buffer. */
        if(in>0 && copy && !wr(s,va,k->buffer,copy)) return NDIS_FAILURE;
        return output(s,a[0],status);
    }
    case NDIS_OP_NdisMReadDmaCounter: {
        const int i=ndis_sysdma_find(s->sysdma,a[0]);
        return i<0?fault(s,"ndis-dma-handle"):ndis_sysdma_counter(s->sysdma,(unsigned)i);
    }
    default:return fault(s,"ndis-dma-operation");
    }
}
/* NT 4.0 DDK (NDIS 4.0) NdisIMSwitchToMiniport: TRUE when the caller may
 * call miniport-only NdisMXxx functions until NdisIMRevertBack, the other
 * MiniportXxx functions of the driver held off meanwhile (a spin lock: the
 * caller runs at DISPATCH_LEVEL until it reverts; a host runs one routine
 * at a time, so only a switch already in effect makes it FALSE);
 * NdisIMRevertBack without the handle of the preceding switch is a fatal
 * error (contained); NdisIMQueueMiniportCallback runs the MiniportCallback
 * (MiniportAdapterContext, CallbackContext) in a MiniportXxx context at
 * DISPATCH_LEVEL, asynchronously here (NDIS_STATUS_PENDING), or answers
 * NDIS_STATUS_FAILURE when it cannot be queued now. */
static bool im_from_miniport(struct ndis_services *s,const struct ndis_miniport *named)
{
    const struct ndis_user_host *h=named->nt->host;const struct ndis_chars32 *c=&named->chars;
    const uint32_t handlers[]={c->initialize,c->halt,c->query,c->set,c->reset,c->send,c->send_packets,c->transfer,
                               c->return_packet,c->check_hang,c->isr,c->handle_irq};
    (void)s;
    for(unsigned d=0;d<h->depth && d<NDIS_HOST_DEPTH;d++)
        for(unsigned i=0;i<sizeof(handlers)/sizeof(handlers[0]);i++) if(handlers[i] && h->active[d].address==handlers[i]) return true;
    return false;
}
static uint32_t im_context(struct ndis_services *s,uint32_t op,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->miniport->nt;
    struct ndis_miniport *named=named_adapter(s,a[0]);
    if(!named || r->host->irql>2) return fault(s,"ndis-im-context-arguments");
    /* Round 32 (agent H): "A call to any of these NdisIMXxx functions from a
     * MiniportXxx code path is a fatal error" (NT 4.0 DDK,
     * NdisIMSwitchToMiniport): a routine of the named adapter's
     * characteristics running in this host call chain. */
    if(im_from_miniport(s,named)) return fault(s,"ndis-im-context-from-miniport");
    switch(op) {
    case NDIS_OP_NdisIMSwitchToMiniport: {
        if(!a[1]) return fault(s,"ndis-im-switch-arguments");
        if(s->im_switch.live) return output(s,a[1],0)?NDIS_FAILURE:0;  /* FALSE */
        uint8_t old=0;
        if(!ndis_nt_raise(r,2,&old)) return NDIS_FAILURE;
        if(!++s->im_switch.serial) s->im_switch.serial=1;
        const uint32_t handle=s->im_switch.serial<<8|old;
        if(output(s,a[1],handle)) return NDIS_FAILURE;
        s->im_switch.handle=handle;s->im_switch.irql=old;s->im_switch.live=true;
        return 1;                                                        /* TRUE */
    }
    case NDIS_OP_NdisIMRevertBack:
        if(!s->im_switch.live || a[1]!=s->im_switch.handle) return fault(s,"ndis-im-revert-without-switch");
        s->im_switch.live=false;
        return ndis_nt_lower(r,s->im_switch.irql)?0:NDIS_FAILURE;
    case NDIS_OP_NdisIMQueueMiniportCallback: {
        /* Round 32 (agent H): run at once when the miniport can take it,
         * as NDIS does when no other MiniportXxx function of the driver
         * holds the miniport (NT 4.0 DDK: NDIS_STATUS_SUCCESS "the function
         * at CallbackRoutine has been run"), i.e. no NdisIMSwitchToMiniport
         * in effect and a nested call available (ndis_mp_inline_callback,
         * on the host's first block: the host's one inline record); else
         * queued (NDIS_STATUS_PENDING). */
        const uint32_t args[2]={named->context,a[2]};
        const bool code=s->binding && s->binding->ops.executable?s->binding->ops.executable(s->binding->ops.context,a[1]):
                                                                ntimage_executable(r->host->image,a[1]);   /* a module's code too */
        if(!s->im_switch.live && code && ndis_mp_inline_callback(s->miniport,a[1],args)) return NDIS_PENDING;
        if(!ndis_nt_deferred_call(r,a[1],2,args,true)) return NDIS_FAILURE;
        return NDIS_PENDING;
    }
    default:return fault(s,"ndis-im-context-operation");
    }
}
uint32_t ndis_service(struct ndis_services *s,uint32_t op,uint32_t arguments)
{
    if(s) s->adapter_call=0;
    uint32_t r=service_call(s,op,arguments);
    if(s) s->adapter_call=0;
    return r;
}
static uint32_t service_call(struct ndis_services *s,uint32_t op,uint32_t arguments)
{
    if(!live(s)) return NDIS_FAILURE;
    if(op>=NDIS_SERVICE_COUNT || !specs[op].implemented) return fault(s,"ndis-unsupported-service");
    uint32_t a[11]={0};
    _Static_assert(sizeof(a)/4>=11,"NdisOpenAdapter takes eleven arguments");
    if(specs[op].argc>sizeof(a)/4) return fault(s,"ndis-service-arguments");
    if(specs[op].argc && !rd(s,arguments,a,specs[op].argc*4)) return NDIS_FAILURE;
    if(op>=NDIS_OP_CiukiVxdNdisRegisterProtocol && op<=NDIS_OP_CiukiVxdNdisRequest) return binding_service(s,op,a);
    if(op>=NDIS_OP_CiukiVxdNdisOpenConfiguration && op<=NDIS_OP_CiukiVxdNdisCompleteDmaTransfer) return vxd_basic(s,op,a,arguments);
    if(op>=NDIS_OP_CiukiVxdNdisInitializeWrapper && op<=NDIS_OP_CiukiVxdNdisCompleteQueryStatistics) {
        /* Service numbers are fixed by the Windows 98 NDIS.VXD table;
         * aliases above are contiguous in exactly that table's order. */
        uint16_t number=(uint16_t)(0x31u+op-NDIS_OP_CiukiVxdNdisInitializeWrapper);
        if(!s->fullmac) return fault(s,"ndis-fullmac-host-absent");
        return ndis_fullmac_service(s->fullmac,number,a,specs[op].argc);
    }
    if((op>=NDIS_OP_NdisRegisterProtocol && op<=NDIS_OP_CiukiOpenRequest) || op==NDIS_OP_NdisCompletePnPEvent)
        return binding_service(s,op,a);
    if(op>=NDIS_OP_NdisMRegisterDmaChannel && op<=NDIS_OP_NdisMReadDmaCounter) return system_dma(s,op,a);   /* round 32 (agent G) */
    if(op>=NDIS_OP_NdisIMSwitchToMiniport && op<=NDIS_OP_NdisIMQueueMiniportCallback) return im_context(s,op,a);
    struct ndis_miniport *m=s->miniport;struct ndis_nt_runtime *r=m->nt;uint8_t old=0;
    /* Round 30: the calls that name an adapter by its handle (a[0]) or by
     * its WrapperConfigurationContext (a[2]) reach the miniport it names:
     * the physical one or an IM instance's virtual miniport. */
    if(s->upper) {
        struct ndis_miniport *named=0;
        switch(op) {
        case NDIS_OP_NdisMSetAttributes:case NDIS_OP_NdisMSetAttributesEx:case NDIS_OP_NdisMIndicateReceivePacket:
        case NDIS_OP_NdisMSendComplete:case NDIS_OP_NdisMSendResourcesAvailable:case NDIS_OP_NdisMResetComplete:
        case NDIS_OP_NdisMQueryInformationComplete:case NDIS_OP_NdisMSetInformationComplete:
        case NDIS_OP_NdisMIndicateStatus:case NDIS_OP_NdisMIndicateStatusComplete:case NDIS_OP_NdisMTransferDataComplete:
        case NDIS_OP_CiukiEthReceive:case NDIS_OP_EthFilterDprIndicateReceive:case NDIS_OP_CiukiEthReceiveComplete:
        case NDIS_OP_EthFilterDprIndicateReceiveComplete:case NDIS_OP_NdisWriteErrorLogEntry:
        case NDIS_OP_NdisMRegisterAdapterShutdownHandler:case NDIS_OP_NdisMDeregisterAdapterShutdownHandler:
            named=ndis_upper_miniport(s->upper,a[0],false);break;
        case NDIS_OP_NdisOpenConfiguration:named=ndis_upper_miniport(s->upper,a[2],true);break;
        /* fx-ndis round 32 (teams): the calls that name one adapter of a
         * driver with several (by MiniportAdapterHandle, or by the
         * interrupt object NdisMRegisterInterrupt filled for it). */
        case NDIS_OP_NdisMRemoveMiniport:case NDIS_OP_NdisMGetDeviceProperty:case NDIS_OP_NdisMAllocateMapRegisters:
        case NDIS_OP_NdisMInitializeScatterGatherDma:case NDIS_OP_NdisMFreeMapRegisters:
        case NDIS_OP_NdisMStartBufferPhysicalMapping:case NDIS_OP_NdisMCompleteBufferPhysicalMapping:
        case NDIS_OP_NdisMAllocateSharedMemory:case NDIS_OP_NdisMAllocateSharedMemoryAsync:case NDIS_OP_NdisMFreeSharedMemory:
        case NDIS_OP_NdisMGetDmaAlignment:case NDIS_OP_NdisReadPciSlotInformation:case NDIS_OP_NdisWritePciSlotInformation:
        case NDIS_OP_NdisMDeregisterIoPortRange:case NDIS_OP_NdisMUnmapIoSpace:case NDIS_OP_NdisMPciAssignResources:
        case NDIS_OP_NdisReadPcmciaAttributeMemory:case NDIS_OP_NdisWritePcmciaAttributeMemory:
            named=ndis_upper_miniport(s->upper,a[0],false);break;
        case NDIS_OP_NdisMRegisterInterrupt:case NDIS_OP_NdisMInitializeTimer:case NDIS_OP_NdisMRegisterIoPortRange:
        case NDIS_OP_NdisMMapIoSpace:case NDIS_OP_NdisMQueryAdapterResources:case NDIS_OP_NdisMQueryAdapterInstanceName:
            named=ndis_upper_miniport(s->upper,a[1],false);break;
        case NDIS_OP_NdisMDeregisterInterrupt:case NDIS_OP_NdisMSynchronizeWithInterrupt:
            for(unsigned k=0;k<s->upper->member_count && !named;k++) {
                struct ndis_miniport *x=s->upper->member[k].miniport;
                if(x && a[0] && x->interrupt_object==a[0]) named=x;
            }
            break;
        default:break;
        }
        if(named) m=named;
    }
    s->adapter_call=m;
    switch(op) {
    case NDIS_OP_NdisEqualString: {
        bool equal;
        return ndis_nt_unicode_equal(r,a[0],a[1],(a[2]&255)!=0,&equal)?equal:fault(s,"ndis-equal-string");
    }
    case NDIS_OP_NdisSystemProcessorCount:
        if(r->host->irql) return fault(s,"ndis-processor-count-irql");
        return 1; /* CiukiOS schedules only CPU 0; no SMP personality. */
    case NDIS_OP_NdisUnicodeStringToAnsiString: {
        struct ndis_nt_string source,dest;uint16_t unicode[256];uint8_t ansi[257];
        if(r->host->irql || !rd(s,a[0],&dest,8) || !rd(s,a[1],&source,8) ||
           (source.length&1) || source.length>source.maximum || source.length>sizeof(unicode) ||
           dest.length>dest.maximum || dest.maximum<=source.length/2 ||
           (source.length && !rd(s,source.buffer,unicode,source.length))) return fault(s,"ndis-ansi-string");
        unsigned count=source.length/2;
        if(count && (uint64_t)dest.buffer<(uint64_t)source.buffer+source.length &&
           (uint64_t)source.buffer<(uint64_t)dest.buffer+count+1) return fault(s,"ndis-ansi-overlap");
        size_t produced,required;
        enum ciuki_ansi_result converted=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),
            unicode,count,ansi,sizeof(ansi)-1,&produced,&required);
        if(converted!=CIUKI_ANSI_OK || produced!=count || required!=count)
            return fault(s,converted==CIUKI_ANSI_INVALID?"ndis-ansi-invalid-utf16":"ndis-ansi-unrepresentable");
        ansi[count]=0;dest.length=(uint16_t)count;
        return wr(s,dest.buffer,ansi,count+1) && wr(s,a[0],&dest,8)?0:NDIS_FAILURE;
    }
    case NDIS_OP_NdisInitializeWrapper:
        /* fx-ndis round 33 (decision 4a): the DriverEntry of another miniport
         * driver of the host's team members gets its own wrapper, found by
         * the DRIVER_OBJECT it passes (SystemSpecific1), as NDIS makes one
         * NDIS_M_DRIVER_BLOCK per driver (ReactOS 0.4.15 ndis miniport.c
         * NdisInitializeWrapper stores SystemSpecific1 as its DriverObject). */
        { struct ndis_miniport *d=s->upper?ndis_upper_driver_entry(s->upper,a[1]):0;
          if(d) { if(d->wrapper_open || a[3]) return fault(s,"ndis-wrapper-init");d->wrapper_open=true;return output(s,a[0],d->wrapper); } }
        /* Round 30 (stage (b)): the DriverEntry of a protocol / IM driver
         * loaded into the host after its adapter's miniport gets a wrapper
         * of its own, as NDIS gives each driver one (ReactOS 0.4.15
         * drivers/network/ndis/ndis/miniport.c NdisInitializeWrapper: one
         * NDIS_M_DRIVER_BLOCK per DriverObject). */
        if(s->component_entry) {
            struct ndis_component *k=s->component_entry<=NDIS_BIND_PROTOCOLS?&s->component[s->component_entry-1]:0;
            if(!k || k->wrapper || a[3]) return fault(s,"ndis-wrapper-init");
            k->wrapper=pool_alloc(s,16);
            return k->wrapper?output(s,a[0],k->wrapper):output(s,a[0],0);
        }
        if(s->wrapper_open || m->state!=NDIS_MP_ENTRY || a[3]) return fault(s,"ndis-wrapper-init");
        s->wrapper_open=true;return output(s,a[0],m->wrapper);
    case NDIS_OP_NdisTerminateWrapper:
        { struct ndis_miniport *d=s->upper?ndis_upper_driver_wrapper(s->upper,a[0]):0;   /* round 33: another driver's */
          if(d) {
              if(!d->wrapper_open || a[1] || (d->state!=NDIS_MP_ENTRY && d->state!=NDIS_MP_REGISTERED && d->state!=NDIS_MP_STOPPED))
                  return fault(s,"ndis-wrapper-terminate");
              d->wrapper_open=false;return 0;
          } }
        { struct ndis_component *k=component_wrapper(s,a[0]);
          if(k) { if(a[1]) return fault(s,"ndis-wrapper-terminate");k->wrapper_closed=true;return 0; } }
        if(!s->wrapper_open || a[0]!=m->wrapper || a[1] || (m->state!=NDIS_MP_STOPPED && m->state!=NDIS_MP_ENTRY)) return fault(s,"ndis-wrapper-terminate");
        s->wrapper_open=false;return 0;
    /* NDIS 5.1 stdcall: NdisMRegisterDevice(6 args, 24 bytes), NdisMDeregisterDevice(1, 4),
     * NdisMSetMiniportSecondary(2, 8), NdisMPromoteMiniport(1, 4).
     * fx-ndis round 31 (lead decision 4): NdisMRegisterDevice(NdisWrapperHandle,
     * DeviceName, SymbolicName, MajorFunctions, pDeviceObject, NdisDeviceHandle)
     * creates the control device through the host's NT services (ReactOS
     * 0.4.15 drivers/network/ndis/ndis/miniport.c NdisMRegisterDevice) on the
     * DRIVER_OBJECT of the wrapper: the miniport's, or a protocol/IM
     * component's own; a handle of neither is "not an NDIS miniport driver"
     * (Microsoft: NDIS_STATUS_NOT_SUPPORTED). Outputs are written only on
     * success. Without the services: the honest refusal of rounds 1-30. */
    case NDIS_OP_NdisMRegisterDevice: {
        if(!s->ops.register_device) {
            if(s->ops.refuse) s->ops.refuse(s->ops.context,r->host->image && r->host->image->file?r->host->image->file:"<unnamed>");
            return NDIS_NOT_SUPPORTED;
        }
        uint32_t driver=0;
        if(s->wrapper_open && a[0]==m->wrapper) driver=m->driver_object;
        else { struct ndis_component *k=component_wrapper(s,a[0]);if(k && !k->wrapper_closed) driver=k->driver; }
        if(!driver) { struct ndis_miniport *d=s->upper?ndis_upper_driver_wrapper(s->upper,a[0]):0;   /* round 33 */
                      if(d && d->wrapper_open) driver=d->driver_object; }
        if(!driver) return NDIS_NOT_SUPPORTED;
        if(!a[4] || !a[5]) return fault(s,"ndis-register-device-output");
        uint32_t device=0,handle=0;
        uint32_t status=s->ops.register_device(s->ops.context,driver,a[1],a[2],a[3],&device,&handle);
        if(!ndis_host_live(r->host)) return NDIS_FAILURE;
        if(status) return status;
        return wr(s,a[4],&device,4) && wr(s,a[5],&handle,4)?NDIS_SUCCESS:fault(s,"ndis-register-device-output");
    }
    case NDIS_OP_NdisMDeregisterDevice: {
        if(!s->ops.deregister_device || !a[0]) return NDIS_FAILURE;
        uint32_t status=s->ops.deregister_device(s->ops.context,a[0]);
        return ndis_host_live(r->host)?status:NDIS_FAILURE;
    }
    case NDIS_OP_NdisMSetMiniportSecondary:case NDIS_OP_NdisMPromoteMiniport:return NDIS_NOT_SUPPORTED;
    case NDIS_OP_NdisMRegisterMiniport:
        { struct ndis_miniport *d=s->upper?ndis_upper_driver_wrapper(s->upper,a[0]):0;   /* round 33: another driver's */
          if(d) return d->wrapper_open?ndis_mp_register(d,a[1],a[2]):NDIS_FAILURE; }
        return s->wrapper_open && a[0]==m->wrapper?ndis_mp_register(m,a[1],a[2]):NDIS_FAILURE;
    case NDIS_OP_NdisMSetAttributes:
        return a[0]==m->adapter &&
            ndis_mp_attributes(m,a[1],0,(a[2]&255)?NDIS_BUS_MASTER:0,a[3])?0:fault(s,"ndis-attributes");
    case NDIS_OP_NdisMSetAttributesEx:
        return a[0]==m->adapter && ndis_mp_attributes(m,a[1],a[2],a[3],a[4])?0:fault(s,"ndis-attributes");
    case NDIS_OP_NdisMRegisterInterrupt:
        return a[1]==m->adapter && ndis_mp_irq(m,a[0],a[2],a[3],a[4]!=0,a[5]!=0,a[6])?NDIS_SUCCESS:NDIS_FAILURE;
    case NDIS_OP_NdisMDeregisterInterrupt:
        if(a[0]!=m->interrupt_object || !m->ops.interrupt(m->ops.context,false,0,0)) return fault(s,"ndis-interrupt-drain");
        m->interrupt_object=0;return 0;
    case NDIS_OP_NdisMSynchronizeWithInterrupt: {
        if(!m->interrupt_object || a[0]!=m->interrupt_object || !ndis_mp_inline(m,a[1],1,a+2,true)) return fault(s,"ndis-interrupt-synchronize");
        return NDIS_PENDING;
    }
    case NDIS_OP_NdisAllocateMemoryWithTag: {
        uint32_t p=ndis_nt_pool(r,0,a[1],a[2]);output(s,a[0],p);return p?NDIS_SUCCESS:NDIS_RESOURCES;
    }
    case NDIS_OP_NdisAllocateMemory: {
        /* HighestAcceptableAddress is a by-value 64-bit PHYSICAL_ADDRESS.
         * fx-ndis round 21 (lead decision 2), ReactOS 0.4.15 memory.c
         * NdisAllocateMemory: NDIS_MEMORY_CONTIGUOUS (1) is physically
         * contiguous memory below HighestAcceptableAddress, NDIS_MEMORY_
         * NONCACHED (2) noncached memory, both served write-back (see
         * shared_allocate). Every pool allocation lies in one physically
         * contiguous run, so the bound is checked on its physical range
         * (also for plain requests: no driver gets memory above the address
         * it accepts). Other flag bits fail as unknown. */
        uint64_t highest=(uint64_t)a[4]<<32|a[3];uint32_t physical=0;
        if(a[2]&~3u || !a[1]) { output(s,a[0],0);return NDIS_FAILURE; }
        uint32_t p=ndis_nt_pool(r,0,a[1],0x7369644e);
        if(!live(s)) return NDIS_FAILURE;
        if(p && (!ndis_nt_pool_physical(r,p,a[1],&physical,NULL) || (uint64_t)physical+a[1]-1>highest)) {
            (void)ndis_nt_free(r,p);p=0;
        }
        if(output(s,a[0],p)) return NDIS_FAILURE;
        return p?NDIS_SUCCESS:NDIS_FAILURE;
    }
    case NDIS_OP_NdisFreeMemory:return ndis_nt_free(r,a[0])?0:fault(s,"ndis-memory-free");
    case NDIS_OP_NdisAllocatePacketPool:return pool_create(s,a,true);
    case NDIS_OP_NdisAllocatePacketPoolEx: {
        uint32_t ex[4]={a[0],a[1],a[2],a[4]};
        if(a[2]<=0xffffu) ex[2]=a[3]>0xffffu-a[2]?0xffffu:a[2]+a[3];
        return pool_create(s,ex,true);
    }
    case NDIS_OP_NdisPacketPoolUsage: {
        int p=pool_index(s,a[0],true);
        return p<0?fault(s,"ndis-pool-usage"):s->pool[p].used;
    }
    case NDIS_OP_NdisGetPoolFromPacket: {
        struct ndis_packet32 p;return rd(s,a[0],&p,56)?p.pool:NDIS_FAILURE;
    }
    case NDIS_OP_NdisInitUnicodeString:return ndis_nt_unicode_init(r,a[0],a[1])?0:NDIS_FAILURE;
    case NDIS_OP_NdisInitAnsiString:return ndis_nt_ansi_init(r,a[0],a[1])?0:NDIS_FAILURE;
    case NDIS_OP_NdisInitializeString:case NDIS_OP_NdisAnsiStringToUnicodeString: {
        bool ok;uint32_t status=op==NDIS_OP_NdisInitializeString?ndis_nt_initialize_string(r,a[0],a[1],&ok):
            ndis_nt_ansi_to_unicode(r,a[0],a[1],false,&ok);
        return ok?status:NDIS_FAILURE;
    }
    case NDIS_OP_NdisGetSystemUpTime:return output(s,a[0],ndis_nt_uptime_ms(r));
    case NDIS_OP_NdisMRemoveMiniport:
        return a[0]==m->adapter && ndis_mp_remove(m)?NDIS_SUCCESS:fault(s,"ndis-remove-miniport");
    case NDIS_OP_NdisGetBufferPhysicalArraySize:
    case NDIS_OP_NdisBufferVirtualAddress: {
        struct ndis_nt_mdl32 b;if(!buffer_view(s,a[0],&b)) return NDIS_FAILURE;
        if(op==NDIS_OP_NdisBufferVirtualAddress) return b.mapped;
        return output(s,a[1],b.bytes?((b.offset&4095u)+b.bytes+4095u)/4096u:1u); /* NDIS_BUFFER_TO_SPAN_PAGES */
    }
    case NDIS_OP_NdisGetFirstBufferFromPacket:case NDIS_OP_NdisGetFirstBufferFromPacketSafe:return first_buffer(s,a);
    case NDIS_OP_NdisCopyFromPacketToPacket:case NDIS_OP_NdisCopyFromPacketToPacketSafe:return packet_copy(s,a);
    case NDIS_OP_NdisUnchainBufferAtBack: {
        /* ReactOS buffer.c: the last buffer leaves the chain; Tail becomes
         * the previous one (or both ends NULL); ValidCounts is cleared. */
        struct ndis_packet32 p;struct ndis_nt_mdl32 b;uint32_t last=0,previous=0;unsigned n=0;
        if(!rd(s,a[0],&p,56)) return NDIS_FAILURE;
        for(uint32_t next=p.head;next;n++) {
            if(n>NDIS_NT_OBJECTS) return fault(s,"ndis-buffer-chain");
            if(!buffer_view(s,next,&b)) return NDIS_FAILURE;
            previous=last;last=next;next=b.next;
        }
        if(last) {
            if(previous) {
                if(!buffer_view(s,previous,&b)) return NDIS_FAILURE;
                b.next=0;if(!wr(s,previous,&b,sizeof(b))) return NDIS_FAILURE;
                p.tail=previous;
            } else p.head=p.tail=0;
            p.valid=0;
            if(!wr(s,a[0],&p,56)) return NDIS_FAILURE;
        }
        return output(s,a[1],last);
    }
    case NDIS_OP_NdisAllocateBufferPool:return pool_create(s,a,false);
    case NDIS_OP_NdisAllocatePacket:return object_create(s,a,true);
    case NDIS_OP_NdisAllocateBuffer:return object_create(s,a,false);
    case NDIS_OP_NdisFreePacketPool:return pool_free(s,a[0],true);
    case NDIS_OP_NdisFreeBufferPool:return pool_free(s,a[0],false);
    case NDIS_OP_NdisFreePacket:return object_free(s,a[0],true);
    case NDIS_OP_NdisFreeBuffer:return object_free(s,a[0],false);
    case NDIS_OP_NdisAdjustBufferLength:
    case NDIS_OP_NdisQueryBufferOffset:
    case NDIS_OP_NdisQueryBufferSafe:
    case NDIS_OP_NdisQueryBuffer:
    case NDIS_OP_NDIS_BUFFER_TO_SPAN_PAGES: {
        unsigned i=0;while(i<NDIS_NT_OBJECTS && (!r->mdl[i].live || r->mdl[i].address!=a[0])) i++;
        struct ndis_nt_mdl32 b;
        if(i==NDIS_NT_OBJECTS || !rd(s,a[0],&b,sizeof(b))) return fault(s,"ndis-buffer-owned");
        if(b.bytes>r->mdl[i].bytes || b.mapped!=r->mdl[i].buffer) return fault(s,"ndis-buffer-bounds");
        if(op==NDIS_OP_NdisAdjustBufferLength) {
            if(a[1]>r->mdl[i].bytes) return fault(s,"ndis-buffer-adjust");
            b.bytes=a[1];return wr(s,a[0],&b,sizeof(b))?0:NDIS_FAILURE;
        }
        if(op==NDIS_OP_NDIS_BUFFER_TO_SPAN_PAGES) return b.bytes?(b.offset+b.bytes+4095)/4096:1;
        output(s,a[1],op==NDIS_OP_NdisQueryBufferOffset?b.offset:b.mapped);return output(s,a[2],b.bytes);
    }
    case NDIS_OP_NdisUnchainBufferAtFront: {
        struct ndis_packet32 p;struct ndis_nt_mdl32 b;uint32_t head;
        if(!rd(s,a[0],&p,56)) return NDIS_FAILURE;head=p.head;
        if(head) {
            if(!rd(s,head,&b,sizeof(b))) return NDIS_FAILURE;
            p.head=b.next;if(!p.head) p.tail=0;p.valid=0;b.next=0;
            if(!wr(s,head,&b,sizeof(b)) || !wr(s,a[0],&p,56)) return NDIS_FAILURE;
        }
        return output(s,a[1],head);
    }
    case NDIS_OP_NdisAllocateSpinLock:
    case NDIS_OP_NdisInitializeReadWriteLock:return ndis_nt_lock_init(r,a[0])?0:fault(s,"ndis-lock-init");
    case NDIS_OP_NdisAcquireSpinLock:
    case NDIS_OP_NdisDprAcquireSpinLock:
    case NDIS_OP_NdisAcquireReadWriteLock: {
        bool dpc=op==NDIS_OP_NdisDprAcquireSpinLock;
        if(op==NDIS_OP_NdisAcquireReadWriteLock && a[1]>1) return fault(s,"ndis-rw-mode");
        if(!ndis_nt_lock(r,a[0],dpc,&old)) return NDIS_FAILURE;
        return output(s,op==NDIS_OP_NdisAcquireReadWriteLock?a[2]:a[0]+4,old);
    }
    case NDIS_OP_NdisReleaseSpinLock:
    case NDIS_OP_NdisDprReleaseSpinLock:
    case NDIS_OP_NdisReleaseReadWriteLock: {
        uint32_t saved=0;bool dpc=op==NDIS_OP_NdisDprReleaseSpinLock;
        if(!dpc && !rd(s,op==NDIS_OP_NdisReleaseReadWriteLock?a[1]:a[0]+4,&saved,4)) return NDIS_FAILURE;
        return saved<=255 && ndis_nt_unlock(r,a[0],dpc,(uint8_t)saved)?0:fault(s,"ndis-lock-release");
    }
    case NDIS_OP_NdisFreeSpinLock:
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->lock[i].initialized && r->lock[i].address==a[0]) {
            if(r->lock[i].held) return fault(s,"ndis-lock-held");r->lock[i].initialized=false;return 0;
        }
        return fault(s,"ndis-lock-free");
    case NDIS_OP_NdisInitializeEvent:return ndis_nt_event_init(r,a[0],true,0,1)?0:fault(s,"ndis-event-init");
    case NDIS_OP_NdisSetEvent:case NDIS_OP_NdisResetEvent: {
        int32_t previous;
        return (op==NDIS_OP_NdisSetEvent?ndis_nt_event_set(r,a[0],1,&previous):ndis_nt_event_reset(r,a[0],&previous))?0:fault(s,"ndis-event-state");
    }
    case NDIS_OP_NdisWaitEvent: {
        int64_t timeout=-(int64_t)a[1]*10000;
        return r->host->irql?fault(s,"ndis-wait-irql"):ndis_nt_wait_begin(r,a,1,false,a[1]?&timeout:0,true);
    }
    case NDIS_OP_NdisMSleep:return ndis_nt_delay_begin(r,(uint64_t)a[0]*10);
    case NDIS_OP_NdisInitializeTimer:case NDIS_OP_NdisMInitializeTimer: {
        bool mini=op==NDIS_OP_NdisMInitializeTimer;
        if(mini && a[1]!=m->adapter) return fault(s,"ndis-timer-adapter");
        return ndis_nt_timer_init(r,a[0]) && ndis_nt_dpc_init(r,a[0]+40,a[mini?2:1],a[mini?3:2])?0:fault(s,"ndis-timer-init");
    }
    case NDIS_OP_NdisSetTimer:case NDIS_OP_NdisMSetPeriodicTimer: {
        bool previous;return ndis_nt_timer_set(r,a[0],-(int64_t)a[1]*10000,a[0] && op==NDIS_OP_NdisMSetPeriodicTimer?a[1]:0,a[0]+40,&previous)?0:fault(s,"ndis-timer-set");
    }
    case NDIS_OP_NdisCancelTimer:case NDIS_OP_NdisMCancelTimer: {
        bool previous;if(!ndis_nt_timer_cancel(r,a[0],&previous)) return fault(s,"ndis-timer-cancel");
        /* Cancel a queued generation as well, but not an executing callback. */
        if(ndis_nt_dpc_remove(r,a[0]+40)) previous=true;
        uint8_t cancelled=previous;return wr(s,a[1],&cancelled,1)?0:NDIS_FAILURE;
    }
    case NDIS_OP_NdisInterlockedIncrement:case NDIS_OP_NdisInterlockedDecrement: {
        uint32_t value;if((a[0]&3) || !rd(s,a[0],&value,4)) return fault(s,"ndis-interlocked");
        value+=op==NDIS_OP_NdisInterlockedIncrement?1u:UINT32_MAX;
        output(s,a[0],value);return value; /* UP, syscall IRQ exclusion */
    }
    case NDIS_OP_NdisInterlockedInsertTailList: {
        uint32_t list[2],last[2],entry[2];
        if(!ndis_nt_lock(r,a[2],false,&old) || !rd(s,a[0],list,8) || !rd(s,list[1],last,8) || last[0]!=a[0]) return fault(s,"ndis-list-state");
        entry[0]=a[0];entry[1]=list[1];uint32_t previous=list[1]==a[0]?0:list[1];
        output(s,list[1],a[1]);output(s,a[0]+4,a[1]);wr(s,a[1],entry,8);
        if(!ndis_nt_unlock(r,a[2],false,old)) return NDIS_FAILURE;return previous;
    }
    case NDIS_OP_NdisInterlockedInsertHeadList: {
        /* ExInterlockedInsertHeadList: the previous first entry, or NULL
         * for an empty list; both neighbours' links are validated first. */
        uint32_t list[2],first[2],entry[2];
        if(!ndis_nt_lock(r,a[2],false,&old) || !rd(s,a[0],list,8) || !rd(s,list[0],first,8) || first[1]!=a[0])
            return fault(s,"ndis-list-state");
        entry[0]=list[0];entry[1]=a[0];uint32_t previous=list[0]==a[0]?0:list[0];
        if(!wr(s,a[1],entry,8) || output(s,list[0]+4,a[1]) || output(s,a[0],a[1]) ||
           !ndis_nt_unlock(r,a[2],false,old)) return NDIS_FAILURE;
        return previous;
    }
    case NDIS_OP_NdisInterlockedRemoveHeadList: {
        /* ExInterlockedRemoveHeadList: NULL when empty; the removed entry's
         * own links are left as Windows leaves them. */
        uint32_t list[2],entry[2],next[2];
        if(!ndis_nt_lock(r,a[1],false,&old) || !rd(s,a[0],list,8)) return fault(s,"ndis-list-state");
        uint32_t removed=0;
        if(list[0]!=a[0]) {
            removed=list[0];
            if(!rd(s,removed,entry,8) || entry[1]!=a[0] || !rd(s,entry[0],next,8) || next[1]!=removed)
                return fault(s,"ndis-list-state");
            if(output(s,a[0],entry[0]) || output(s,entry[0]+4,a[0])) return NDIS_FAILURE;
        }
        return ndis_nt_unlock(r,a[1],false,old)?removed:NDIS_FAILURE;
    }
    case NDIS_OP_NdisGetCurrentSystemTime: {
        /* KeQuerySystemTime: 100 ns units since 1601-01-01 UTC. */
        uint64_t now=r->ops.time_of_day?r->ops.time_of_day(r->ops.context):0;
        if(!now && r->ops.system_time) now=r->ops.system_time(r->ops.context);
        uint32_t value[2]={(uint32_t)now,(uint32_t)(now>>32)};
        return wr(s,a[0],value,8)?0:NDIS_FAILURE;
    }
    case NDIS_OP_NdisScheduleWorkItem:
        /* Always NDIS_STATUS_SUCCESS (Microsoft); a malformed item faults. */
        return ndis_nt_work_schedule(r,a[0])?NDIS_SUCCESS:NDIS_FAILURE;
    case NDIS_OP_NdisOpenFile:return open_file(s,a);
    case NDIS_OP_NdisMapFile: {
        int i=file_slot(s,a[2]);
        if(i<0 || r->host->irql>2) return fault(s,"ndis-file-handle");
        if(s->file[i].mapped) return output(s,a[0],NDIS_ALREADY_MAPPED);
        if(output(s,a[1],s->file[i].buffer)) return NDIS_FAILURE;
        s->file[i].mapped=true;return output(s,a[0],NDIS_SUCCESS);
    }
    case NDIS_OP_NdisUnmapFile: {
        int i=file_slot(s,a[0]);
        if(i<0 || r->host->irql) return fault(s,"ndis-file-handle");
        s->file[i].mapped=false;return 0;
    }
    case NDIS_OP_NdisCloseFile: {
        int i=file_slot(s,a[0]);
        if(i<0 || r->host->irql) return fault(s,"ndis-file-handle");
        ndis_nt_host_free(r,s->file[i].buffer);ndis_nt_host_free(r,s->file[i].handle);
        memset(&s->file[i],0,sizeof(s->file[i]));return 0;
    }
    case NDIS_OP_NdisIMGetCurrentPacketStack: {
        /* One location per host descriptor, zeroed when allocated: a
         * miniport sees no IMReserved state from a driver above it. */
        uint32_t stack=ndis_mp_packet_stack(m,a[0],object_index(s,a[0],true)>=0);
        uint8_t remaining=1;
        if(!stack) return fault(s,"ndis-packet-stack");
        return wr(s,a[1],&remaining,1)?stack:NDIS_FAILURE;
    }
    /* Round 32 (agent H, teams): each adapter its own map registers (its own
     * DMA adapter object on Windows); PhysicalMapRegister indices are the
     * adapter's own, from 0. */
    case NDIS_OP_NdisMAllocateMapRegisters: {
        unsigned base=0;
        if(a[0]!=m->adapter || !m->attributes_set || !(m->attributes&NDIS_BUS_MASTER) || a[1] || (a[2]!=1 && a[2]!=2) ||
           !ndis_nt_dma_reserve_for(r,m->adapter,a[3],a[4],&base)) return NDIS_RESOURCES;
        m->map_base=base;m->map_count=a[3];return NDIS_SUCCESS;
    }
    case NDIS_OP_NdisMInitializeScatterGatherDma: {
        unsigned base=0;
        if(a[0]!=m->adapter || !m->attributes_set || !(m->attributes&NDIS_BUS_MASTER) || a[1]>1 || !a[2]) return NDIS_NOT_SUPPORTED;
        if(!ndis_nt_dma_reserve_for(r,m->adapter,NDIS_RING_SLOTS,NDIS_RING_FRAME,&base)) return NDIS_RESOURCES;
        m->map_base=base;m->map_count=NDIS_RING_SLOTS;m->sg=true;return NDIS_SUCCESS;
    }
    case NDIS_OP_NdisMFreeMapRegisters:
        if(a[0]!=m->adapter || !ndis_nt_dma_release_for(r,m->adapter)) return fault(s,"ndis-map-registers-live");
        m->map_base=m->map_count=0;return 0;
    case NDIS_OP_NdisMStartBufferPhysicalMapping: {
        struct ndis_nt_segment segments[NDIS_NT_MAP_REGISTERS];unsigned count=NDIS_NT_MAP_REGISTERS;
        if(a[0]!=m->adapter || a[3]>1 || a[2]>=m->map_count || !ndis_nt_dma_start(r,m->map_base+a[2],a[1],a[3]?MM_PIN_TO_DEVICE:MM_PIN_FROM_DEVICE,
            UINT32_MAX,1,0,UINT32_MAX,segments,&count)) return fault(s,"ndis-dma-map");
        if(!dma_enable(s)) return fault(s,"ndis-bus-master-enable");
        for(unsigned i=0;i<count;i++) { uint32_t unit[4]={segments[i].physical,0,segments[i].bytes,0};
            if(!wr(s,a[4]+i*16,unit,16)) return NDIS_FAILURE; }
        return output(s,a[5],count);
    }
    case NDIS_OP_NdisMCompleteBufferPhysicalMapping:
        return a[0]==m->adapter && a[2]<m->map_count && r->dma[m->map_base+a[2]].mdl==a[1] &&
            ndis_nt_dma_complete(r,m->map_base+a[2],m->generation,r->dma[m->map_base+a[2]].pin.ticket)?0:fault(s,"ndis-dma-complete");
    case NDIS_OP_NdisMAllocateSharedMemory: {
        uint32_t at=0,physical[2]={0};
        if(a[0]==m->adapter && !shared_allocate(s,a[1],a[2],&at,physical,0)) return NDIS_FAILURE;
        output(s,a[3],at);return wr(s,a[4],physical,8)?0:NDIS_FAILURE;
    }
    case NDIS_OP_NdisMAllocateSharedMemoryAsync: {
        /* ReactOS 0.4.15 drivers/network/ndis/ndis/memory.c: the common
         * buffer is allocated as NdisMAllocateSharedMemory allocates it and
         * the miniport's AllocateCompleteHandler receives it (NULL when the
         * allocation failed) with the physical address by reference, at
         * DISPATCH_LEVEL as Microsoft documents MiniportAllocateComplete
         * (ReactOS calls it from a PASSIVE work item). Without the handler
         * the memory could never reach the driver: NDIS_STATUS_FAILURE. */
        if(a[0]!=m->adapter || r->host->irql>2) return fault(s,"ndis-shared-async");
        if(!m->chars.allocate_complete) return NDIS_FAILURE;
        uint32_t at=0,physical[2]={0},record=pool_alloc(s,8);
        if(!record) return NDIS_FAILURE;
        if(!shared_allocate(s,a[1],a[2],&at,physical,0) || !wr(s,record,physical,8)) return NDIS_FAILURE;
        if(!ndis_mp_allocate_complete(m,at,record,a[1],a[3])) {
            for(unsigned i=0;at && i<16;i++) if(s->shared[i].live && s->shared[i].address==at) {
                if(mm_unpin) (void)mm_unpin(&s->shared[i].pin,m->generation);
                s->shared[i].live=false;
            }
            if(at) ndis_nt_free(r,at);
            ndis_nt_free(r,record);return NDIS_FAILURE;
        }
        return NDIS_PENDING;
    }
    case NDIS_OP_NdisMFreeSharedMemory:
        for(unsigned i=0;i<16;i++) if(s->shared[i].live && s->shared[i].address==a[3]) {
            /* Cached must repeat the allocation's (Microsoft NdisMFreeSharedMemory); round 21 serves both. */
            if(a[0]!=m->adapter || a[1]!=s->shared[i].bytes || ((a[2]&255)!=0)!=s->shared[i].cached ||
               a[4]!=s->shared[i].physical || a[5] ||
               !mm_unpin || mm_unpin(&s->shared[i].pin,m->generation) || !ndis_nt_free(r,a[3])) return fault(s,"ndis-shared-free");
            s->shared[i].live=false;return 0;
        }
        return fault(s,"ndis-shared-foreign");
    case NDIS_OP_NdisMGetDmaAlignment:return a[0]==m->adapter?4096:0;
    case NDIS_OP_NdisReadPciSlotInformation:case NDIS_OP_NdisWritePciSlotInformation: {
        if(a[0]!=m->adapter || a[1] || !a[4] || a[4]>256) return 0;
        uint8_t data[256];bool write=op==NDIS_OP_NdisWritePciSlotInformation;
        if(write && !rd(s,a[3],data,a[4])) return 0;
        unsigned n=s->ops.pci(s->ops.context,write,a[2],data,a[4]);
        return n<=a[4] && (write || wr(s,a[3],data,n))?n:0;
    }
    case NDIS_OP_NdisMRegisterIoPortRange: {
        uint32_t port=a[1]==m->adapter && m->attributes_set?s->ops.port(s->ops.context,a[2],a[3],false):0;
        output(s,a[0],port);return port?NDIS_SUCCESS:NDIS_FAILURE;
    }
    case NDIS_OP_NdisMDeregisterIoPortRange:
        return a[0]==m->adapter && a[1]==a[3] && s->ops.port(s->ops.context,a[1],a[2],true)?0:fault(s,"ndis-port-release");
    case NDIS_OP_NdisMMapIoSpace: {
        uint32_t va=a[1]==m->adapter && m->attributes_set && !a[3]?s->ops.mmio(s->ops.context,a[2],a[4],false):0;
        output(s,a[0],va);return va?NDIS_SUCCESS:NDIS_FAILURE;
    }
    case NDIS_OP_NdisMUnmapIoSpace:return a[0]==m->adapter && s->ops.mmio(s->ops.context,a[1],a[2],true)?0:fault(s,"ndis-mmio-release");
    case NDIS_OP_NdisMQueryAdapterResources: {
        uint8_t data[NDIS_PNP_LIST_BYTES];uint32_t capacity;if(a[1]!=m->adapter || !rd(s,a[3],&capacity,4)) return fault(s,"ndis-resource-handle");
        unsigned n;
        if(s->child_resources && !m->team_member) {                  /* round 26: List[0]'s partial list of START's list */
            uint32_t offset=0,size=0;
            if(!s->child_bytes) return output(s,a[0],NDIS_FAILURE);
            if(!rd(s,s->resources_raw,data,s->child_bytes) || !ndis_pnp_partial_of(data,s->child_bytes,&offset,&size))
                return fault(s,"ndis-resource-list");
            memmove(data,data+offset,size);n=size;
        } else n=s->ops.resources(s->ops.context,data,sizeof(data));
        if(!n || n>sizeof(data)) return fault(s,"ndis-resource-list");
        output(s,a[3],n);if(capacity<n) return output(s,a[0],NDIS_INVALID_LENGTH);
        wr(s,a[2],data,n);return output(s,a[0],NDIS_SUCCESS);
    }
    case NDIS_OP_NdisMPciAssignResources:
        if(s->child_resources && a[0]==m->adapter && !m->team_member) {  /* round 26: &AllocatedResources->List[0].PartialResourceList */
            output(s,a[2],s->child_bytes?s->resources_raw+12u:0);return s->child_bytes?NDIS_SUCCESS:NDIS_FAILURE;
        }
        if(m->team_member && a[0]==m->adapter && !m->member_resource_list) {   /* round 32: its own function's list */
            uint8_t list[128];unsigned count=s->ops.resources(s->ops.context,list,sizeof(list));
            if(!count || count>sizeof(list) || !(m->member_resource_list=pool_alloc(s,count)) ||
               !wr(s,m->member_resource_list,list,count)) return fault(s,"ndis-resource-list");
        }
        if(m->team_member) { output(s,a[2],a[0]==m->adapter?m->member_resource_list:0);return a[0]==m->adapter && !a[1]?NDIS_SUCCESS:NDIS_FAILURE; }
        output(s,a[2],a[0]==m->adapter?s->resource_list:0);return a[0]==m->adapter && !a[1]?NDIS_SUCCESS:NDIS_FAILURE;
    case NDIS_OP_NdisOpenConfiguration: {
        if(r->host->irql) return fault(s,"ndis-configuration-irql");
        /* Round 31: a virtual miniport's instance names its own key. */
        char instance[NDIS_BIND_NAME]="";unsigned component=0,view=m->virtual_adapter?2u:0u;
        if(a[2]==m->config && m->virtual_adapter) virtual_instance(s,m,instance,&component);
        /* Round 32 (agent H): a team member's own driver key (view 5). */
        const struct ndp_manifest *source=0;
        if(a[2]==m->config && m->team_member && s->ops.instance) {
            char tag[16]="";s->ops.instance(s->ops.context,tag);
            if(tag[0]=='@') {
                memcpy(instance,tag,sizeof(tag));view=5;
                /* Round 33 (decision 4b): its own package's INF defaults. */
                if(s->ops.instance_package) source=s->ops.instance_package(s->ops.context);
            }
        }
        uint32_t handle=a[2]==m->config?config_open(s,view,component,"",instance,0):0;
        if(handle && source) { int slot=config_handle(s,handle);if(slot>=0) s->configuration[slot].source=source; }
        output(s,a[1],handle);return output(s,a[0],handle?NDIS_SUCCESS:NDIS_FAILURE);
    }
    case NDIS_OP_NdisOpenConfigurationKeyByName:return config_subkey(s,a,false);
    case NDIS_OP_NdisOpenConfigurationKeyByIndex:return config_subkey(s,a,true);
    case NDIS_OP_NdisCloseConfiguration: {
        int i=config_handle(s,a[0]);if(i<0 || r->host->irql) return fault(s,"ndis-config-close");
        for(unsigned j=0;j<32;j++) if(s->config_value[j].handle==a[0]) {
            if(!ndis_nt_free(r,s->config_value[j].address)) return fault(s,"ndis-config-value-free");
            s->config_value[j].address=s->config_value[j].handle=0;
        }
        memset(&s->configuration[i],0,sizeof(s->configuration[i]));return ndis_nt_free(r,a[0])?0:NDIS_FAILURE;
    }
    case NDIS_OP_NdisReadConfiguration:return read_configuration(s,a);
    case NDIS_OP_NdisWriteConfiguration:return write_configuration(s,a);
    case NDIS_OP_NdisMGetDeviceProperty:return device_property(s,a);
    case NDIS_OP_NdisOpenProtocolConfiguration:return open_protocol_configuration(s,a);
    case NDIS_OP_NdisIMCopySendPerPacketInfo:case NDIS_OP_NdisIMCopySendCompletePerPacketInfo: {
        /* ReactOS 0.4.15 drivers/network/ndis/ndis/buffer.c: both copy the
         * NDIS_PACKET_EXTENSION (12 per-packet info pointers, NDIS 5.1
         * MaxPerPacketInfo) from SrcPacket to DstPacket; each packet's
         * extension follows its NDIS_PACKET_OOB_DATA (32 bytes) at
         * Private.NdisPacketOobOffset. */
        uint16_t oob[2];uint8_t extension[48];
        if(!rd(s,a[0]+30,&oob[0],2) || !rd(s,a[1]+30,&oob[1],2) ||
           !rd(s,a[1]+oob[1]+32u,extension,sizeof(extension)) || !wr(s,a[0]+oob[0]+32u,extension,sizeof(extension))) return 0;
        return 0;
    }
    case NDIS_OP_NdisReadPcmciaAttributeMemory:return attribute_memory(s,a,false);
    case NDIS_OP_NdisWritePcmciaAttributeMemory:return attribute_memory(s,a,true);
    case NDIS_OP_NdisReadNetworkAddress: {
        int handle=config_handle(s,a[3]);
        if(handle<0 || r->host->irql) return fault(s,"ndis-network-address-handle");
        uint8_t address[NDP_DATA/2]={0};unsigned digits=0;bool found=false;
        static const uint16_t keyword[]={'N','e','t','w','o','r','k','A','d','d','r','e','s','s'};
        struct ndp_value_view p;uint32_t type,bytes;uint8_t unit[2];
        if(config_parameter(s,(unsigned)handle,keyword,sizeof(keyword)/sizeof(keyword[0]),&p) &&
           ndis_config_measure(&p,&type,&bytes) && type==2) {
            found=true;
            for(unsigned j=0;j<bytes;j+=2) {
                if(!ndis_config_piece(&p,j,unit,2)) { found=false;break; }
                unsigned c=pe_u16(unit);if(!c) break;if(c=='-') continue;
                unsigned digit=c>='0' && c<='9'?c-'0':c>='A' && c<='F'?c-'A'+10:c>='a' && c<='f'?c-'a'+10:16;
                if(digit==16 || digits==sizeof(address)*2) { found=false;break; }
                address[digits/2]=(uint8_t)((address[digits/2]<<4)|digit);digits++;
            }
        }
        unsigned slot=0;while(slot<32 && s->config_value[slot].address) slot++;
        if(!found || !digits || (digits&1)) return output(s,a[0],NDIS_FAILURE);
        if(slot==32) return output(s,a[0],NDIS_RESOURCES);
        unsigned length=digits/2;
        uint32_t at=pool_alloc(s,length);if(!at) return output(s,a[0],NDIS_RESOURCES);
        if(!wr(s,at,address,length)) return NDIS_FAILURE;
        s->config_value[slot].address=at;s->config_value[slot].handle=a[3];
        output(s,a[1],at);output(s,a[2],length);return output(s,a[0],NDIS_SUCCESS);
    }
    case NDIS_OP_NdisMQueryAdapterInstanceName:
        /* Round 33 (decision 4a): a team member answers with its own
         * package's name (its device's FriendlyName). */
        if(a[1]!=m->adapter || !(m->team_member && m->instance_name?m->instance_name:s->instance_string)) return NDIS_FAILURE;
        { struct ndis_nt_string name;uint8_t text[256];
          if(!rd(s,m->team_member && m->instance_name?m->instance_name:s->instance_string,&name,8) || !name.maximum || ((name.maximum|name.length)&1) ||
             name.maximum>sizeof(text) || name.length>name.maximum ||
             !rd(s,name.buffer,text,name.maximum)) return NDIS_FAILURE;
          uint32_t at=pool_alloc(s,name.maximum);if(!at) return NDIS_RESOURCES;
          if(!wr(s,at,text,name.maximum)) return NDIS_FAILURE;name.buffer=at;
          return wr(s,a[0],&name,8)?NDIS_SUCCESS:NDIS_FAILURE; }
    case NDIS_OP_NdisMRegisterAdapterShutdownHandler:
        if(a[0]!=m->adapter || m->shutdown || !ntimage_executable(r->host->image,a[2])) return fault(s,"ndis-shutdown-register");
        m->shutdown=a[2];m->shutdown_context=a[1];return 0;
    case NDIS_OP_NdisMDeregisterAdapterShutdownHandler:
        if(a[0]!=m->adapter) return fault(s,"ndis-shutdown-handle");m->shutdown=m->shutdown_context=0;return 0;
    case NDIS_OP_NdisMRegisterUnloadHandler:
        /* Round 30: a component driver's unload handler is recorded; round
         * 31: the orderly unload runs it (native_ndis.c ndis_native_unload). */
        { struct ndis_component *k=component_wrapper(s,a[0]);
          if(k) { if(!a[1] || k->unload) return fault(s,"ndis-unload-register");k->unload=a[1];return 0; } }
        { struct ndis_miniport *d=s->upper?ndis_upper_driver_wrapper(s->upper,a[0]):0;   /* round 33: another driver's */
          if(d) { if(!d->wrapper_open || !ntimage_executable(r->host->image,a[1]) || d->unload) return fault(s,"ndis-unload-register");
                  d->unload=a[1];return 0; } }
        if(a[0]!=m->wrapper || !ntimage_executable(r->host->image,a[1]) || m->unload) return fault(s,"ndis-unload-register");
        m->unload=a[1];return 0;
    case NDIS_OP_NdisGetRoutineAddress: {
        struct ndis_nt_string name;uint16_t text[128];
        if(!rd(s,a[0],&name,8) || !name.length || (name.length&1) || name.length>name.maximum || name.length>sizeof(text) ||
           !rd(s,name.buffer,text,name.length)) return 0;
        /* Round 29: the host's own open-block and receive veneers (Ciuki*)
         * are no ndis.sys routines; MmGetSystemRoutineAddress-style lookups
         * return NULL for them, as Windows does for an unknown name. */
        for(unsigned i=0;i<NDIS_SERVICE_COUNT;i++) if(specs[i].implemented && strncmp(specs[i].name,"Ciuki",5)) {
            unsigned j=0;for(;j<name.length/2 && specs[i].name[j] && specs[i].name[j]==text[j];j++);
            if(j==name.length/2 && !specs[i].name[j]) return veneer(s,(enum ndis_service_operation)i);
        }
        return 0;
    }
    case NDIS_OP_NdisWriteErrorLogEntry:case NDIS_OP_NdisWriteEventLogEntry: {
        uint32_t values[16];
        if(op==NDIS_OP_NdisWriteErrorLogEntry) {
            if(a[0]!=m->adapter || a[2]>16 || !rd(s,arguments+12,values,a[2]*4)) return fault(s,"ndis-log-bounds");
            s->ops.log(s->ops.context,a[1],values,a[2]);return 0;
        }
        if(a[0]!=m->adapter || a[3] || a[5]>sizeof(values) || (a[5] && !rd(s,a[6],values,a[5]))) return NDIS_FAILURE;
        s->ops.log(s->ops.context,a[1],values,a[5]/4);return NDIS_SUCCESS;
    }
    case NDIS_OP_NdisMIndicateReceivePacket: {
        uint32_t packets[NDIS_RING_SLOTS];
        return a[0]==m->adapter && a[2] && a[2]<=NDIS_RING_SLOTS && rd(s,a[1],packets,a[2]*4) &&
            ndis_mp_receive(m,packets,a[2])?0:fault(s,"ndis-receive-indication");
    }
    case NDIS_OP_NdisMSendComplete:return a[0]==m->adapter && ndis_mp_send_complete(m,a[1],a[2])?0:fault(s,"ndis-send-completion");
    case NDIS_OP_NdisMSendResourcesAvailable:return a[0]==m->adapter && ndis_mp_send_resources(m)?0:fault(s,"ndis-send-resources");
    case NDIS_OP_NdisMResetComplete:return a[0]==m->adapter && a[2]<=1 && ndis_mp_reset_complete(m,a[1],a[2])?0:fault(s,"ndis-reset-completion");
    case NDIS_OP_NdisMQueryInformationComplete:case NDIS_OP_NdisMSetInformationComplete:
        return a[0]==m->adapter && ndis_mp_oid_complete(m,op==NDIS_OP_NdisMSetInformationComplete,a[1])?0:fault(s,"ndis-oid-completion");
    case NDIS_OP_NdisMIndicateStatus:case NDIS_OP_NdisMIndicateStatusComplete:
        if(a[0]!=m->adapter) return fault(s,"ndis-status-handle");
        if(op==NDIS_OP_NdisMIndicateStatusComplete) ndis_mp_status_buffer(m,0,0,0,true);
        else ndis_mp_status_buffer(m,a[1],a[2],a[3],false);
        return 0;
    case NDIS_OP_NdisMTransferDataComplete:
        return a[0]==m->adapter && ndis_mp_transfer_complete(m,a[1],a[2],a[3])?0:fault(s,"ndis-transfer-completion");
    case NDIS_OP_CiukiEthReceive:
    case NDIS_OP_EthFilterDprIndicateReceive:
        return a[0]==m->adapter && ndis_mp_lookahead(m,a[1],a[3],a[4],a[5],a[6],a[7])?0:fault(s,"ndis-lookahead");
    case NDIS_OP_CiukiEthReceiveComplete:
    case NDIS_OP_EthFilterDprIndicateReceiveComplete:return a[0]==m->adapter?0:fault(s,"ndis-lookahead-complete");
    default:return fault(s,"ndis-unsupported-service");
    }
}
