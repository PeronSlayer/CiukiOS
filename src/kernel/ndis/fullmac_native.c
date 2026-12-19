/* SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "fullmac_native.h"
#include "vxd.h"
#include "execution.h"
#include <ciuki/kernel.h>
#include <ciuki/net.h>

enum phase { FMN_READY,FMN_ENTRY,FMN_ADD,FMN_OPEN,FMN_QUERY,FMN_RUNNING,FMN_CLOSE,FMN_REMOVE,FMN_UNLOAD,FMN_EXIT,FMN_STOPPED,FMN_FAILED };
/* NDIS_MEDIUM values supported by the Windows 98 generation. The MAC,
 * rather than an Ethernet-only bootstrap, selects its actual medium. */
static const uint32_t initial_media[]={0,1,2,3,4,5,6,7,8,9,10};
#define CONTROL_COOKIE 0x10000u
#define TX_COOKIE 0x20000u
#define RX_COOKIE 0x30000u
#define FOREIGN_OPEN 0x80000000u
#define FOREIGN_CLOSE 0x90000000u
#define FOREIGN_SEND 0xa0000000u
#define FOREIGN_REQUEST 0xb0000000u
#define FOREIGN_RESET 0xc0000000u
#define FOREIGN_RX 0xd0000000u
#define FOREIGN_ID 0x0fffffffu
#define FMN_TAG 0x634d644eu
struct fmn_timer { struct fmn_timer *next;uint32_t object,function,context,token;uint64_t due;bool armed; };
struct fmn_adapter { struct fmn_adapter *next;uint32_t adapter,function,context,token,dma_channel;bool done,information,master; };
struct fmn_open { struct fmn_open *next;uint32_t id,upper,lower,request;unsigned receives;bool receive_complete; };
struct fmn_packet { struct fmn_packet *next;struct fmn_open *open;uint32_t id,original,packet,descriptor,data,bytes,header;bool receive,probe; };
struct ndis_fullmac_native {
    struct ndis_fullmac engine;
    struct ndis_native *native;
    enum phase phase;
    uint32_t entry,exit,entry_token,exit_token,driver,name,mac,adapter,binding;
    uint32_t request,buffer;
    unsigned query;
    bool stopping,control_pending,published,shutting,shutdown_done,peer_seen;
    uint32_t foreign_serial;struct fmn_open *opens;struct fmn_packet *packets;
    struct { uint32_t packet,buffer,descriptor,token;unsigned slot;bool live; } tx[NDIS_RING_SLOTS];
    uint32_t tx_consumed,rx_published,rx_credit[NDIS_RING_SLOTS];
    struct { uint32_t packet,buffer,descriptor,total;uint8_t header[14];bool live; } rx;
    struct { struct trap_frame frame;uint32_t token,value,object,registration;uint8_t irql;bool active,parked,ready,direct,sync,wait_irq; } inline_call[NDIS_HOST_DEPTH];
    struct fmn_timer *timers;
    struct fmn_adapter *shutdown;
};
static int read_guest(void *ctx,uint32_t at,void *out,uint32_t bytes)
{ struct ndis_native *n=ctx;return n->nt.ops.read(n->nt.ops.context,at,out,bytes); }
static int write_guest(void *ctx,uint32_t at,const void *in,uint32_t bytes)
{ struct ndis_native *n=ctx;return n->nt.ops.write(n->nt.ops.context,at,in,bytes); }
static uint32_t allocate(void *ctx,uint32_t bytes) { return ndis_nt_pool(&((struct ndis_native *)ctx)->nt,0,bytes,FMN_TAG); }
static int release(void *ctx,uint32_t at) { return ndis_nt_free(&((struct ndis_native *)ctx)->nt,at); }
static void *store(void *ctx,void *old,uint32_t before,uint32_t bytes)
{ struct ndis_native *n=ctx;return n->nt.ops.store?n->nt.ops.store(n->nt.ops.context,old,before,bytes):0; }
static bool executable(void *ctx,uint32_t fn)
{ struct ndis_native *n=ctx;const struct ntimage *image=ndis_host_image_at(&n->host,fn);return image && ntimage_executable(image,fn); }
static int enqueue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    struct ndis_native *n=ctx;struct ndis_user_host *h=&n->host;
    if(kind!=NDIS_HOST_INLINE) return ndis_native_enqueue(n,kind,fn,argc,args,ndis_execution_now(),token);
    if(!n->fullmac || !h->depth || h->depth>=NDIS_HOST_DEPTH || h->irql>2 || h->synchronized) return 0;
    unsigned d=h->depth-1;
    if(n->fullmac->inline_call[d].token || n->miniport.call[d].active) return 0;
    if(!ndis_native_enqueue(n,kind,fn,argc,args,ndis_execution_now(),token)) return 0;
    n->fullmac->inline_call[d].token=*token;n->fullmac->inline_call[d].irql=h->irql;
    n->fullmac->inline_call[d].active=true;h->inline_token[d]=*token;h->irql=2;return 1;
}
static int result(void *ctx,uint32_t token,uint32_t *value)
{
    struct ndis_native *n=ctx;
    if(n->fullmac) for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) if(n->fullmac->inline_call[i].token==token) {
        if(!n->fullmac->inline_call[i].ready) return 0;
        *value=n->fullmac->inline_call[i].value;
        n->fullmac->inline_call[i].token=0;n->fullmac->inline_call[i].ready=false;return 1;
    }
    return ndis_native_take_result(n,n->host.generation,token,value);
}
static void fault(void *ctx,const char *why)
{
    struct ndis_native *n=ctx;n->miniport.state=NDIS_MP_FAILED;
    if(n->fullmac) n->fullmac->phase=FMN_FAILED;
    ndis_host_stop(&n->host,why,0,0,ndis_execution_now());
}
static void failed(struct ndis_fullmac_native *f,uint32_t status,bool entry)
{
    struct ndis_native *n=f->native;
    klog("[ndis] fullmac %s failed status=%08x driver=%s",entry?"entry":"start",status,n->host.image->file);
    f->phase=FMN_FAILED;n->miniport.state=NDIS_MP_STOPPED;
    n->miniport.entry_failed=entry;n->miniport.init_failed=!entry;n->miniport.entry_status=status;
}
static void link_report(struct ndis_fullmac_native *f,bool carrier)
{
    struct ndis_native *n=f->native;n->miniport.carrier=carrier;
    if(n->netif) { n->netif->link=carrier?NET_LINK_UP:NET_LINK_DOWN;
        if(!carrier && n->netif->bridge_epoch!=UINT32_MAX) n->netif->bridge_epoch++; }
}
/* Win9x NDIS_ADAPTER_INFORMATION has two-byte packing. Port descriptors are
 * {InitialPort,NumberOfPorts,PortOffset*} at 26. The CM already owns these
 * grants; reject ranges outside them before publishing a translated port.
 * Activation runs nested and returns the actual NdisRegisterAdapter result. */
static uint32_t resources_dma(struct ndis_native *n,uint32_t adapter,uint32_t info)
{
    (void)info;struct fmn_adapter *s=n->fullmac->shutdown;while(s && s->adapter!=adapter) s=s->next;
    if(!s || !s->information || !s->master) return NDIS_FM_SUCCESS;
    /* Original NDIS.VXD B2C0 activates first, then A4FE claims a channel
     * only for Master && AdapterType == Isa. This is cascade arbitration,
     * not the subordinate NdisMRegisterDmaChannel map-buffer service. */
    if(!n->nonpci) return NDIS_FM_RESOURCES;
    unsigned index;uint32_t status=ndis_sysdma_register_master(&n->sysdma,s->dma_channel,adapter,&index);
    if(status==NDIS_SYSDMA_SUCCESS) n->isa_bus_master_used=true;
    return status;
}
static uint32_t resources(void *ctx,uint32_t adapter,uint32_t context,uint32_t info,bool acquire)
{
    struct ndis_native *n=ctx;
    if(!acquire) {
        int i=ndis_sysdma_find(&n->sysdma,adapter);
        if(i>=0 && n->sysdma.channel[i].cascade) ndis_sysdma_deregister(&n->sysdma,(unsigned)i);
        if(n->fullmac) for(struct fmn_adapter *s=n->fullmac->shutdown;s;s=s->next) if(s->adapter==adapter) { s->function=s->context=0;s->information=false; }
        return NDIS_FM_SUCCESS;
    }
    if(!info) return NDIS_FM_SUCCESS;
    uint8_t header[26];if(!read_guest(n,info,header,sizeof(header))) return NDIS_FM_FAILURE;
    uint32_t count=pe_u32(header+22),activate=pe_u32(header+6);
    struct fmn_adapter *s=n->fullmac->shutdown;while(s && s->adapter!=adapter) s=s->next;
    if(!s) { s=store(n,0,0,sizeof(*s));if(!s) return NDIS_FM_RESOURCES;
        memset(s,0,sizeof(*s));s->adapter=adapter;s->next=n->fullmac->shutdown;n->fullmac->shutdown=s; }
    /* Copy resource metadata before the nested activation, just as the
     * original does; the caller's AdapterInformation may be on its stack. */
    s->information=true;s->dma_channel=pe_u32(header);s->master=header[4] && pe_u32(header+10)==1;
    if(info>UINT32_MAX-26u || count>(UINT32_MAX-info-26u)/12u) return NDIS_FM_FAILURE;
    /* Validate the whole table before writing any output pointer. */
    for(unsigned pass=0;pass<2;pass++) for(uint32_t i=0;i<count;i++) {
        uint32_t d[3];if(!read_guest(n,info+26u+12u*i,d,sizeof(d)) || !d[1] || d[0]>=65536 || d[1]>65536-d[0]) return NDIS_FM_FAILURE;
        uint32_t port=n->ndis.ops.port(n->ndis.ops.context,d[0],d[1],false);if(!port) return NDIS_FM_RESOURCES;
        if(pass && d[2] && !write_guest(n,d[2],&port,4)) return NDIS_FM_FAILURE;
    }
    if(activate) {
        if(!executable(n,activate) || !n->host.depth || n->host.depth>=NDIS_HOST_DEPTH) return NDIS_FM_FAILURE;
        uint32_t args[3]={adapter,context,pe_u32(header)},token=0;unsigned depth=n->host.depth-1;
        if(!enqueue(n,NDIS_HOST_INLINE,activate,3,args,&token)) return NDIS_FM_RESOURCES;
        n->fullmac->inline_call[depth].direct=true;n->fullmac->inline_call[depth].registration=adapter;
        n->fullmac->inline_call[depth].object=info;
        /* ActivateAdapter is called by RegisterAdapter at its caller's IRQL. */
        n->host.irql=n->fullmac->inline_call[depth].irql;return NDIS_FM_PENDING;
    }
    return resources_dma(n,adapter,info);
}
static void registered(void *ctx,uint32_t adapter,uint32_t context,bool live)
{
    (void)context;struct ndis_native *n=ctx;
    if(live && !n->fullmac->adapter) n->fullmac->adapter=adapter;
}
static bool publish_rx(struct ndis_fullmac_native *f,const uint8_t *frame,unsigned bytes)
{
    struct ndis_native *n=f->native;struct ndis_ring_shared *s=&n->channel.shared->rx;
    unsigned slot=NDIS_RING_SLOTS;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) {
        uint32_t credit=__atomic_load_n(&n->channel.shared->rx_credit[i],__ATOMIC_ACQUIRE);
        if(credit && credit!=f->rx_credit[i]) { slot=i;break; }
    }
    if(slot==NDIS_RING_SLOTS || f->rx_published==UINT32_MAX) return false;
    uint32_t token=__atomic_load_n(&n->channel.shared->rx_credit[slot],__ATOMIC_ACQUIRE);
    memcpy(s->frames[slot],frame,bytes);
    s->descriptor[f->rx_published%NDIS_RING_SLOTS]=(struct ndis_ring_descriptor){n->host.generation,token,slot,
        offsetof(struct ndis_ring_shared,frames)+slot*NDIS_RING_STRIDE,bytes};
    f->rx_credit[slot]=token;__atomic_store_n(&s->published,++f->rx_published,__ATOMIC_RELEASE);
    return ndis_channel_doorbell(&n->channel,n->host.generation)!=0;
}
static struct fmn_open *foreign_binding(struct ndis_fullmac_native *f,uint32_t binding,bool lower)
{
    for(struct fmn_open *p=f->opens;p;p=p->next) if((lower?p->lower:p->upper)==binding) return p;
    return 0;
}
static void foreign_open_free(struct ndis_fullmac_native *f,struct fmn_open *p)
{
    struct fmn_open **at=&f->opens;while(*at && *at!=p) at=&(*at)->next;
    if(*at) { *at=p->next;(void)store(f->native,p,sizeof(*p),0); }
}
static void foreign_packet_free(struct ndis_fullmac_native *f,struct fmn_packet *p)
{
    struct ndis_native *n=f->native;struct fmn_packet **at=&f->packets;while(*at && *at!=p) at=&(*at)->next;
    if(*at) *at=p->next;
    if(p->packet) (void)release(n,p->packet);if(p->descriptor) (void)release(n,p->descriptor);if(p->data) (void)release(n,p->data);
    (void)store(n,p,sizeof(*p),0);
}
static struct fmn_packet *foreign_packet(struct ndis_fullmac_native *f,struct fmn_open *o,uint32_t bytes,uint32_t header,bool rx)
{
    if(f->foreign_serial==FOREIGN_ID) return 0;
    struct ndis_native *n=f->native;struct fmn_packet *p=store(n,0,0,sizeof(*p));if(!p) return 0;
    memset(p,0,sizeof(*p));p->id=++f->foreign_serial;p->open=o;p->bytes=bytes;p->header=header;p->receive=rx;
    p->packet=allocate(n,NDIS_PACKET_BYTES);p->descriptor=allocate(n,16);p->data=allocate(n,bytes);
    p->next=f->packets;f->packets=p;
    if(!p->packet || !p->descriptor || !p->data) { foreign_packet_free(f,p);return 0; }
    uint32_t length=bytes-header,packet[8]={1,length,p->descriptor,p->descriptor,0,1,0,1};
    uint32_t buffer[4]={0,p->data+header,0,length};
    if(!write_guest(n,p->packet,packet,sizeof(packet)) || !write_guest(n,p->descriptor,buffer,sizeof(buffer))) { foreign_packet_free(f,p);return 0; }
    return p;
}
static void foreign_receive_complete(struct ndis_fullmac_native *f,struct fmn_open *p)
{
    if(p->receive_complete && !p->receives) {
        p->receive_complete=false;(void)ndis_bind_receive_complete(&f->native->binding,p->upper);
    }
}
static void receive_complete(void *ctx,uint32_t binding)
{
    struct ndis_native *n=ctx;struct fmn_open *p=foreign_binding(n->fullmac,binding,true);
    if(p) { p->receive_complete=true;foreign_receive_complete(n->fullmac,p); }
}
static uint32_t receive(void *ctx,uint32_t binding,uint32_t context,uint32_t header,uint32_t hb,uint32_t look,uint32_t lb,uint32_t total)
{
    struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;
    if(f->phase!=FMN_RUNNING || hb>n->miniport.total || total>n->miniport.total-hb || (!hb && !total)) return NDIS_FM_NOT_ACCEPTED;
    if(binding!=f->binding) {
        struct fmn_open *o=foreign_binding(f,binding,true);if(!o) return NDIS_FM_NOT_ACCEPTED;
        struct fmn_packet *p=foreign_packet(f,o,hb+total,hb,true);if(!p) return NDIS_FM_RESOURCES;
        uint8_t chunk[256];
        for(uint32_t done=0;done<hb;) { uint32_t count=hb-done>sizeof(chunk)?sizeof(chunk):hb-done;
            if(header>UINT32_MAX-done || !read_guest(n,header+done,chunk,count) || !write_guest(n,p->data+done,chunk,count)) { foreign_packet_free(f,p);return NDIS_FM_FAILURE; }done+=count; }
        if(lb<total) {
            o->receives++;uint32_t answer=ndis_fullmac_transfer(&f->engine,binding,context,0,total,p->packet,FOREIGN_RX|p->id);
            if(answer==NDIS_FM_PENDING) return NDIS_FM_SUCCESS;
            o->receives--;foreign_packet_free(f,p);return answer;
        }
        for(uint32_t done=0;done<total;) { uint32_t count=total-done>sizeof(chunk)?sizeof(chunk):total-done;
            if(look>UINT32_MAX-done || !read_guest(n,look+done,chunk,count) || !write_guest(n,p->data+hb+done,chunk,count)) { foreign_packet_free(f,p);return NDIS_FM_FAILURE; }done+=count; }
        int accepted=ndis_bind_receive_frame(&n->binding,o->upper,p->data,p->bytes,hb);foreign_packet_free(f,p);
        if(accepted) f->peer_seen=true;
        return accepted?NDIS_FM_SUCCESS:NDIS_FM_NOT_ACCEPTED;
    }
    if(n->miniport.medium || hb!=14 || total>NDIS_ETH_FRAME-hb) return NDIS_FM_NOT_ACCEPTED;
    if(lb<total) {
        if(f->rx.live) return NDIS_FM_RESOURCES;
        f->rx.packet=allocate(n,NDIS_PACKET_BYTES);f->rx.buffer=allocate(n,total);f->rx.descriptor=allocate(n,16);
        f->rx.live=true;f->rx.total=total;
        uint32_t packet[8]={1,total,f->rx.descriptor,f->rx.descriptor,0,1,0,1};
        uint32_t buffer[4]={0,f->rx.buffer,0,total};
        uint32_t answer=NDIS_FM_RESOURCES;
        if(f->rx.packet && f->rx.buffer && f->rx.descriptor && read_guest(n,header,f->rx.header,14) &&
           write_guest(n,f->rx.packet,packet,sizeof(packet)) && write_guest(n,f->rx.descriptor,buffer,sizeof(buffer)))
            answer=ndis_fullmac_transfer(&f->engine,binding,context,0,total,f->rx.packet,RX_COOKIE);
        if(answer==NDIS_FM_PENDING) return NDIS_FM_SUCCESS;
        if(f->rx.packet) (void)release(n,f->rx.packet);if(f->rx.buffer) (void)release(n,f->rx.buffer);
        if(f->rx.descriptor) (void)release(n,f->rx.descriptor);memset(&f->rx,0,sizeof(f->rx));return answer;
    }
    uint8_t *frame=store(n,0,0,hb+total);if(!frame) return NDIS_FM_RESOURCES;
    if(!read_guest(n,header,frame,hb) || (total && !read_guest(n,look,frame+hb,total))) {
        (void)store(n,frame,hb+total,0);fault(n,"ndis-fullmac-receive-buffer");return NDIS_FM_FAILURE;
    }
    bool accepted=publish_rx(f,frame,hb+total);(void)store(n,frame,hb+total,0);
    return accepted?NDIS_FM_SUCCESS:NDIS_FM_NOT_ACCEPTED;
}
static void status(void *ctx,uint32_t binding,uint32_t value,uint32_t buffer,uint32_t bytes,bool complete)
{
    struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;
    if(binding!=f->binding) {
        struct fmn_open *p=foreign_binding(f,binding,true);
        if(p) (void)ndis_bind_status_binding(&n->binding,p->upper,value,buffer,bytes,complete);
        return;
    }
    if(complete) return;
    if(value==0x4001000b) link_report(f,true);
    else if(value==0x4001000c || value==0x40010007) link_report(f,false);
}
static void packet_release(struct ndis_fullmac_native *f,unsigned i)
{
    struct ndis_native *n=f->native;
    if(f->tx[i].descriptor) (void)release(n,f->tx[i].descriptor);
    if(f->tx[i].buffer) (void)release(n,f->tx[i].buffer);
    if(f->tx[i].packet) (void)release(n,f->tx[i].packet);
    memset(&f->tx[i],0,sizeof(f->tx[i]));
}
static bool valid_mac(const uint8_t p[6])
{ uint8_t any=0,all=255;for(unsigned i=0;i<6;i++) { any|=p[i];all&=p[i]; }return !(p[0]&1) && any && all!=255; }
static const struct { uint32_t oid,bytes;bool set; } queries[]={
    {0x10104,4,false}, /* OID_GEN_MEDIA_IN_USE */
    {0x10106,4,false}, /* OID_GEN_MAXIMUM_FRAME_SIZE */
    {0x10111,4,false}, /* OID_GEN_MAXIMUM_TOTAL_SIZE */
    {0x01010101,6,false}, /* OID_802_3_PERMANENT_ADDRESS */
    {0x01010102,6,false}, /* OID_802_3_CURRENT_ADDRESS */
    {0x10114,4,false}, /* OID_GEN_MEDIA_CONNECT_STATUS */
    {0x1010e,4,true}, /* OID_GEN_CURRENT_PACKET_FILTER */
    {0x1010f,4,true}, /* OID_GEN_CURRENT_LOOKAHEAD */
};
static void running(struct ndis_fullmac_native *f)
{
    struct ndis_native *n=f->native;
    f->phase=FMN_RUNNING;n->miniport.state=NDIS_MP_RUNNING;
    n->miniport.context=f->binding?ndis_fullmac_binding_context(&f->engine,f->binding):0;
    n->miniport.lookahead=n->miniport.medium?0:n->miniport.mtu;n->miniport.filter=n->miniport.medium?0:9;
    if(n->binding.live) {
        char name[NDIS_BIND_NAME];ndis_native_device_name(n,name);
        if(!ndis_bind_adapter_add(&n->binding,0,name,n->miniport.medium,f->adapter,n->miniport.context) ||
           !ndis_bind_adapter_running(&n->binding,0,true)) { fault(n,"ndis-fullmac-protocol-publish");return; }
        f->published=true;n->miniport.engine_adapter=0;
    }
    klog("[ndis] fullmac running medium=%u driver=%s",n->miniport.medium,n->host.image->file);
}
static int request_start(struct ndis_fullmac_native *f,bool set,uint32_t oid,const void *in,uint32_t bytes,uint32_t cookie)
{
    struct ndis_native *n=f->native;struct ndis_request32 r={.type=set?1u:0u,.oid=oid,.buffer=f->buffer,.length=bytes};
    uint32_t guard[2]={0x4e444953,0xa55a3cc3};
    if(bytes>NDIS_CONTROL_BYTES || !write_guest(n,f->request,&r,sizeof(r)) ||
       (bytes && in && !write_guest(n,f->buffer,in,bytes)) || !write_guest(n,f->buffer+bytes,guard,sizeof(guard))) return 0;
    return ndis_fullmac_request(&f->engine,f->binding,f->request,cookie)==NDIS_FM_PENDING;
}
static bool lower_applies(void *ctx,unsigned adapter) { (void)ctx;return adapter==0; }
static uint32_t lower_open(void *ctx,uint32_t binding,unsigned adapter,const uint32_t *media,unsigned count,uint32_t options,uint32_t addressing)
{
    struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;
    if(!f || adapter || f->phase!=FMN_RUNNING || f->stopping || f->foreign_serial==FOREIGN_ID) return NDIS_FM_ADAPTER_NOT_FOUND;
    struct fmn_open *p=store(n,0,0,sizeof(*p));if(!p) return NDIS_FM_RESOURCES;
    memset(p,0,sizeof(*p));p->id=++f->foreign_serial;p->upper=binding;p->next=f->opens;f->opens=p;
    uint32_t answer=ndis_fullmac_open(&f->engine,f->adapter,media,count,options,addressing,FOREIGN_OPEN|p->id,&p->lower);
    if(answer!=NDIS_FM_PENDING) foreign_open_free(f,p);return answer;
}
static uint32_t lower_close(void *ctx,uint32_t binding)
{
    struct ndis_native *n=ctx;struct fmn_open *p=foreign_binding(n->fullmac,binding,false);
    return p?ndis_fullmac_close(&n->fullmac->engine,p->lower,FOREIGN_CLOSE|p->id):NDIS_FM_FAILURE;
}
static uint32_t lower_request(void *ctx,uint32_t binding,uint32_t request)
{
    struct ndis_native *n=ctx;struct fmn_open *p=foreign_binding(n->fullmac,binding,false);if(!p || p->request) return NDIS_FM_FAILURE;
    p->request=request;uint32_t answer=ndis_fullmac_request(&n->fullmac->engine,p->lower,request,FOREIGN_REQUEST|p->id);
    if(answer!=NDIS_FM_PENDING) p->request=0;return answer;
}
static uint32_t lower_reset(void *ctx,uint32_t binding)
{
    struct ndis_native *n=ctx;struct fmn_open *p=foreign_binding(n->fullmac,binding,false);
    return p?ndis_fullmac_reset(&n->fullmac->engine,p->lower,FOREIGN_RESET|p->id):NDIS_FM_FAILURE;
}
static uint32_t lower_send(void *ctx,uint32_t binding,uint32_t packet)
{
    struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;struct fmn_open *o=foreign_binding(f,binding,false);if(!o) return NDIS_FM_FAILURE;
    uint32_t original[8];if(!read_guest(n,packet,original,sizeof(original))) return NDIS_FM_FAILURE;
    /* Each protocol retains its actual buffer ABI; the Win9x MAC gets its own buffers.
     * Copying also protects each protocol's private packet from MAC writes. */
    bool vxd=ndis_bind_vxd_open(&n->binding,binding);
    uint32_t current=original[2],slow=current,fast=current,total=0,last=0;
    while(current) {
        uint32_t mdl[7]={0};if(!read_guest(n,current,mdl,vxd?16u:sizeof(mdl))) return NDIS_FM_FAILURE;
        if(vxd) { mdl[5]=mdl[3];mdl[3]=mdl[1]; }
        if(total>n->miniport.total || mdl[5]>n->miniport.total-total) return NDIS_FM_FAILURE;
        total+=mdl[5];last=current;current=mdl[0];
        if(slow && !read_guest(n,slow,&slow,4)) return NDIS_FM_FAILURE;
        for(unsigned i=0;i<2 && fast;i++) if(!read_guest(n,fast,&fast,4)) return NDIS_FM_FAILURE;
        if(fast && fast==slow) return NDIS_FM_FAILURE;
    }
    if(!total || last!=original[3]) return NDIS_FM_FAILURE;
    struct fmn_packet *p=foreign_packet(f,o,total,0,false);if(!p) return NDIS_FM_RESOURCES;p->original=packet;
    uint8_t chunk[256];uint32_t done=0;current=original[2];
    while(current) {
        uint32_t mdl[7]={0};if(!read_guest(n,current,mdl,vxd?16u:sizeof(mdl))) { foreign_packet_free(f,p);return NDIS_FM_FAILURE; }
        if(vxd) { mdl[5]=mdl[3];mdl[3]=mdl[1]; }
        for(uint32_t offset=0;offset<mdl[5];) {
            uint32_t count=mdl[5]-offset>sizeof(chunk)?sizeof(chunk):mdl[5]-offset;
            if(mdl[3]>UINT32_MAX-offset || !read_guest(n,mdl[3]+offset,chunk,count) || !write_guest(n,p->data+done,chunk,count)) { foreign_packet_free(f,p);return NDIS_FM_FAILURE; }
            offset+=count;done+=count;
        }
        current=mdl[0];
    }
    struct ndis_activation *a=n->packet_admission;
    if(n->miniport.medium && a && f->peer_seen && a->state==NDIS_ACT_TESTING && !a->attempt) {
        if(!ndis_activation_probe(a,ndis_execution_now())) { foreign_packet_free(f,p);return NDIS_FM_RESOURCES; }
        ndis_activation_packet(a,false,true);p->probe=true;
    }
    uint32_t answer=ndis_fullmac_send(&f->engine,o->lower,p->packet,FOREIGN_SEND|p->id);
    if(answer!=NDIS_FM_PENDING && p->probe) ndis_activation_packet(a,true,false);
    if(answer!=NDIS_FM_PENDING) foreign_packet_free(f,p);return answer;
}
static bool foreign_complete(struct ndis_fullmac_native *f,enum ndis_fm_operation op,uint32_t binding,uint32_t cookie,uint32_t value,uint32_t extra,uint32_t done)
{
    if(!(cookie&0x80000000u)) return false;
    struct ndis_native *n=f->native;uint32_t id=cookie&FOREIGN_ID;
    if(op==NDIS_FM_SEND || op==NDIS_FM_TRANSFER) {
        struct fmn_packet *p=f->packets;while(p && p->id!=id) p=p->next;
        if(!p || p->open->lower!=binding || p->receive!=(op==NDIS_FM_TRANSFER)) { fault(n,"ndis-fullmac-protocol-packet-owner");return true; }
        struct fmn_open *o=p->open;
        if(op==NDIS_FM_SEND) {
            if(p->probe) ndis_activation_packet(n->packet_admission,true,!value);
            (void)ndis_bind_send_complete(&n->binding,0,p->original,value);
        }
        else {
            if(done>p->bytes-p->header) { fault(n,"ndis-fullmac-protocol-transfer-count");return true; }
            if(!value && done==p->bytes-p->header && ndis_bind_receive_frame(&n->binding,o->upper,p->data,p->bytes,p->header)) f->peer_seen=true;
            o->receives--;
        }
        foreign_packet_free(f,p);foreign_receive_complete(f,o);return true;
    }
    struct fmn_open *p=f->opens;while(p && p->id!=id) p=p->next;
    if(!p || p->lower!=binding) { fault(n,"ndis-fullmac-protocol-binding-owner");return true; }
    if(op==NDIS_FM_OPEN && (cookie&~FOREIGN_ID)==FOREIGN_OPEN) {
        (void)ndis_bind_lower_open_complete(&n->binding,p->upper,value,extra,done);
        if(value) foreign_open_free(f,p);
    } else if(op==NDIS_FM_CLOSE && (cookie&~FOREIGN_ID)==FOREIGN_CLOSE) {
        (void)ndis_bind_lower_close_complete(&n->binding,p->upper,value);if(!value) foreign_open_free(f,p);
    } else if(op==NDIS_FM_REQUEST && (cookie&~FOREIGN_ID)==FOREIGN_REQUEST) {
        struct ndis_request32 r={0};if(!p->request || !read_guest(n,p->request,&r,40)) { fault(n,"ndis-fullmac-protocol-request-owner");return true; }
        p->request=0;(void)ndis_bind_request_complete(&n->binding,0,value,r.done,r.needed);
    } else if(op==NDIS_FM_RESET && (cookie&~FOREIGN_ID)==FOREIGN_RESET) (void)ndis_bind_reset_complete(&n->binding,0,value);
    else fault(n,"ndis-fullmac-protocol-operation-owner");
    return true;
}
static void complete(void *ctx,enum ndis_fm_operation op,uint32_t binding,uint32_t cookie,uint32_t value,uint32_t extra,uint32_t done)
{
    (void)extra;(void)done;struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;
    if(!f) return;
    if(foreign_complete(f,op,binding,cookie,value,extra,done)) return;
    if(op==NDIS_FM_TRANSFER && cookie==RX_COOKIE) {
        if(!f->rx.live || binding!=f->binding || done>f->rx.total) { fault(n,"ndis-fullmac-transfer-owner");return; }
        if(!value && done==f->rx.total) {
            uint8_t *frame=store(n,0,0,14+done);
            if(frame) {
                memcpy(frame,f->rx.header,14);
                if(!read_guest(n,f->rx.buffer,frame+14,done)) { (void)store(n,frame,14+done,0);fault(n,"ndis-fullmac-transfer-data");return; }
                (void)publish_rx(f,frame,14+done);(void)store(n,frame,14+done,0);
            }
        }
        (void)release(n,f->rx.packet);(void)release(n,f->rx.buffer);(void)release(n,f->rx.descriptor);
        memset(&f->rx,0,sizeof(f->rx));return;
    }
    if(op==NDIS_FM_SEND && (cookie&0xffff0000u)==TX_COOKIE) {
        unsigned i=cookie&0xffffu;
        if(i>=NDIS_RING_SLOTS || !f->tx[i].live || binding!=f->binding) { fault(n,"ndis-fullmac-tx-completion");return; }
        if(!ndis_channel_tx_complete(&n->channel,n->host.generation,f->tx[i].slot,f->tx[i].token,value? -1:0)) {
            fault(n,"ndis-fullmac-tx-token");return;
        }
        packet_release(f,i);return;
    }
    if(op==NDIS_FM_REQUEST) {
        struct ndis_request32 r;uint32_t guard[2];
        if(!read_guest(n,f->request,&r,sizeof(r)) || r.length>NDIS_CONTROL_BYTES || r.done>r.length ||
           !read_guest(n,f->buffer+r.length,guard,sizeof(guard)) || guard[0]!=0x4e444953 || guard[1]!=0xa55a3cc3) {
            fault(n,"ndis-fullmac-request-bounds");return;
        }
        if(cookie==CONTROL_COOKIE) {
            n->miniport.control.status=value;n->miniport.control.written=r.done;n->miniport.control.needed=r.needed;
            n->miniport.control.completed=true;n->miniport.control.live=false;f->control_pending=false;return;
        }
        if(f->phase!=FMN_QUERY || cookie!=f->query || f->query>=sizeof(queries)/sizeof(queries[0])) { fault(n,"ndis-fullmac-request-owner");return; }
        if(value || (!queries[f->query].set && r.done!=queries[f->query].bytes)) { failed(f,value?value:NDIS_INVALID_LENGTH,false);return; }
        uint8_t data[6]={0};if(!read_guest(n,f->buffer,data,queries[f->query].bytes)) { fault(n,"ndis-fullmac-request-data");return; }
        uint32_t scalar=pe_u32(data);
        switch(f->query) {
        case 0: if(scalar!=n->miniport.medium) { failed(f,NDIS_FM_UNSUPPORTED_MEDIA,false);return; }break;
        case 1: if(!scalar || (!n->miniport.medium && (scalar<576 || scalar>1500))) { failed(f,NDIS_INVALID_LENGTH,false);return; }n->miniport.mtu=scalar;break;
        case 2: if(!scalar || scalar<n->miniport.mtu || (!n->miniport.medium && (scalar<14 || scalar>NDIS_ETH_FRAME))) { failed(f,NDIS_INVALID_LENGTH,false);return; }n->miniport.total=scalar;break;
        case 3:case 4:
            if(!n->miniport.medium && !valid_mac(data)) { failed(f,NDIS_FM_FAILURE,false);return; }
            memcpy(f->query==3?n->miniport.permanent:n->miniport.address,data,6);break;
        case 5: if(scalar>1) { failed(f,NDIS_FM_FAILURE,false);return; }link_report(f,!scalar);break;
        default:break;
        }
        f->query++;return;
    }
    if(op==NDIS_FM_ADD && f->phase==FMN_ADD) {
        if(value) { failed(f,value,false);return; }
        f->adapter=ndis_fullmac_adapter(&f->engine,0);
        if(!f->adapter) { failed(f,NDIS_FM_ADAPTER_NOT_FOUND,false);return; }
        f->phase=FMN_OPEN;
        if(ndis_fullmac_open(&f->engine,f->adapter,initial_media,sizeof(initial_media)/sizeof(initial_media[0]),0,0,0,&f->binding)!=NDIS_FM_PENDING) failed(f,NDIS_FM_RESOURCES,false);
    } else if(op==NDIS_FM_OPEN && f->phase==FMN_OPEN) {
        if(value) { f->binding=0;failed(f,value,false);return; }
        if(done>=sizeof(initial_media)/sizeof(initial_media[0])) { fault(n,"ndis-fullmac-open-medium");return; }
        n->miniport.medium=initial_media[done];
        f->phase=FMN_QUERY;n->miniport.state=NDIS_MP_CONFIGURING;
    } else if(op==NDIS_FM_CLOSE && f->phase==FMN_CLOSE) {
        if(value) { fault(n,"ndis-fullmac-close-failed");return; }
        f->binding=0;f->phase=FMN_REMOVE;
    } else if(op==NDIS_FM_REMOVE && f->phase==FMN_REMOVE) {
        if(value) { fault(n,"ndis-fullmac-remove-failed");return; }
        f->adapter=0;
    } else if(op==NDIS_FM_UNLOAD && f->phase==FMN_UNLOAD) {
        if(value) { fault(n,"ndis-fullmac-unload-failed");return; }
        f->mac=0;
    }
}
static bool interrupt_owned(struct ndis_native *n,uint32_t object)
{
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) if(n->isrs[i].live && n->isrs[i].fullmac && n->isrs[i].object==object) return true;
    return false;
}
/* Legacy CONFIGMG payloads are documented in Microsoft's Win95-era
 * US5748980 appendix (MEM16/IO12/IRQ8/DMA4), with compatibility flag values
 * retained in Microsoft's cfgmgr32.h. The NDIS0056 consumer copies16 bytes:
 * bytes beyond a short payload are unspecified; initialize them to zero. */
static bool config_descriptor(const struct ndis_cm_item *x,uint8_t raw[16])
{
    struct ndis_cm_item memory;
    if(x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY)) {
        /* IOConfig M is system memory; use Win9x's MEM_DES, since its
         * IO_DES has neither wide addresses nor a memory-space flag. The
         * I/O decode flags do not describe memory cache/write attributes. */
        if(x->flags&~(NDIS_CM_IO_MEMORY|3u)) return false;
        memory=*x;memory.type=NDIS_CM_MEM;memory.flags=NDIS_CM_MEM_32BIT;x=&memory;
    }
    memset(raw,0,16);
    if(!x->length || x->length-1u>UINT32_MAX-x->start) return false;
    if(x->type==NDIS_CM_MEM) {
        pe_put16(raw+2,20);pe_put32(raw+4,x->start);pe_put32(raw+8,x->start+x->length-1u);
        uint16_t flags=(x->flags&NDIS_CM_MEM_READONLY)?0u:1u;
        if(x->flags&NDIS_CM_MEM_32BIT) flags|=2u;if(x->flags&NDIS_CM_MEM_PREFETCH) flags|=4u;
        if(x->flags&NDIS_CM_MEM_WRITEONLY) flags|=8u;if(x->flags&NDIS_CM_MEM_COMBINED) flags|=16u;
        if(x->flags&NDIS_CM_MEM_CACHEABLE) flags|=32u;pe_put16(raw+12,flags);return true;
    }
    if(x->type==NDIS_CM_DMA) {
        if(x->start>7) return false;
        raw[0]=x->flags&7u;raw[1]=(uint8_t)x->start;return true;
    }
    if(x->type==NDIS_CM_IRQ) {
        if(x->start>15) return false;
        /* Legacy ConfigMgr bit1 is LEVEL; modern NT bit1 is EDGE. */
        uint16_t flags=(x->flags&NDIS_CM_IRQ_SHARE)?1u:0u;if(x->flags&NDIS_CM_IRQ_LEVEL) flags|=2u;
        pe_put16(raw,flags);pe_put16(raw+2,(uint16_t)x->start);pe_put16(raw+6,(uint16_t)(1u<<x->start));return true;
    }
    if(x->type==NDIS_CM_IO) {
        /* CONFIGMG.VXD 9:0F68 builds the original IO_DES: count/type at
         * 0/2, WORD base/end at 4/6, flags at 8, alias/decode at 10/11.
         * Its ISA PnP IO builder uses flags=0 and alias=4, decode=3 for
         * ten address bits, or alias=decode=0 for sixteen. PCI.VXD
         * 3:138E likewise uses flags=0 and alias=FF for positive decode.
         * Alias is the multiplier of 256; Decode is the high-address
         * mask (US5748980 CONFIGMG appendix). Never use NT fIOD bits.
         * This legacy record cannot describe a memory-space IOConfig
         * or a port outside the original 16-bit address space. */
        if((x->flags&~3u) || x->start>UINT16_MAX || x->length-1u>UINT16_MAX-x->start) return false;
        pe_put16(raw+2,12);pe_put16(raw+4,(uint16_t)x->start);pe_put16(raw+6,(uint16_t)(x->start+x->length-1u));
        switch(x->flags&3u) {
        case NDIS_CM_DECODE_10:raw[10]=4;raw[11]=3;break;
        case NDIS_CM_DECODE_12:raw[10]=16;raw[11]=15;break;
        case NDIS_CM_DECODE_POSITIVE:raw[10]=255;break;
        default:break;
        }
        return true;
    }
    return false;
}
static bool resource_item(struct ndis_native *n,unsigned i,struct ndis_cm_item *out)
{
    if(n->nonpci) { if(i>=n->isa.count) return false;*out=n->isa.item[i];return true; }
    if(i==6 && n->pci.irq_line) {
        *out=(struct ndis_cm_item){.type=NDIS_CM_IRQ,.flags=NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE,.start=n->pci.irq_line,.length=1};return true;
    }
    if(i>=6 || !n->hardware || !n->hardware->bar_bytes[i]) return false;
    bool io=(n->pci.bar[i]&1u)!=0;
    *out=(struct ndis_cm_item){.type=io?NDIS_CM_IO:NDIS_CM_MEM,.flags=io?NDIS_CM_DECODE_16:NDIS_CM_MEM_32BIT,
        .start=n->pci.bar[i]&(io?~3u:~15u),.length=n->hardware->bar_bytes[i]};
    if(!io && (n->pci.bar[i]&8u)) out->flags|=NDIS_CM_MEM_PREFETCH;return true;
}
static uint32_t platform_service(void *ctx,uint16_t number,const uint32_t *a,unsigned count)
{
    struct ndis_native *n=ctx;struct ndis_fullmac_native *f=n->fullmac;
    if(!f) return NDIS_FM_FAILURE;
    if(number==0x4a && count==1) {
        /* Private query for the copied default DMA channel, used only
         * when Win9x NDIS_DMA_DESCRIPTION.ChannelSpecified is false. */
        if(!ndis_fullmac_has_adapter(&f->engine,a[0])) return UINT32_MAX;
        for(struct fmn_adapter *s=f->shutdown;s;s=s->next) if(s->adapter==a[0] && s->information) return s->dma_channel;
        return UINT32_MAX;
    }
    if((number==0x43 && count==3) || (number==0x47 && count==1)) {
        if(!ndis_fullmac_has_adapter(&f->engine,a[0]) || (number==0x43 && (!a[2] || !executable(n,a[2])))) {
            fault(n,"ndis-fullmac-shutdown-owner");return NDIS_FM_FAILURE;
        }
        struct fmn_adapter *s=f->shutdown;while(s && s->adapter!=a[0]) s=s->next;
        if(number==0x47) { if(s) s->function=s->context=0;return 0; }
        if(f->shutting) { fault(n,"ndis-fullmac-shutdown-late");return NDIS_FM_FAILURE; }
        if(!s) { s=store(n,0,0,sizeof(*s));if(!s) { fault(n,"ndis-fullmac-shutdown-memory");return NDIS_FM_FAILURE; }
            memset(s,0,sizeof(*s));s->adapter=a[0];s->next=f->shutdown;f->shutdown=s; }
        s->function=a[2];s->context=a[1];s->done=false;return 0;
    }
    if(number==0x56 && count==7) {
        if(a[1]!=n->miniport.config) return NDIS_FM_FAILURE;
        unsigned entries=n->nonpci?n->isa.count:7u;
        /* Validate every matching descriptor before publishing any output. */
        for(unsigned pass=0;pass<2;pass++) {
            uint32_t bytes=0;
            for(unsigned i=0;i<entries;i++) {
                struct ndis_cm_item x;uint8_t raw[16];if(!resource_item(n,i,&x)) continue;
                unsigned type=x.type==NDIS_CM_IO && (x.flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:x.type;
                if(a[3] && type!=a[3]) continue;
                if(!config_descriptor(&x,raw)) return NDIS_FM_NOT_SUPPORTED;
                if(pass && bytes<=a[4] && 16u<=a[4]-bytes) {
                    if(bytes>UINT32_MAX-a[2] || !write_guest(n,a[2]+bytes,raw,16)) { fault(n,"ndis-vxd-resource-buffer");return NDIS_FM_FAILURE; }
                }
                if(bytes>UINT32_MAX-16u) return NDIS_FM_FAILURE;bytes+=16u;
            }
        }
        return NDIS_FM_SUCCESS;
    }
    if(number==0x0c && count==2) {
        uint32_t t[3];if(!read_guest(n,a[0],t,sizeof(t)) || !executable(n,t[1])) { fault(n,"ndis-vxd-timer-object");return NDIS_FM_FAILURE; }
        struct fmn_timer *timer=f->timers;while(timer && timer->object!=a[0]) timer=timer->next;
        if(!timer) { timer=store(n,0,0,sizeof(*timer));if(!timer) return NDIS_FM_RESOURCES;
            memset(timer,0,sizeof(*timer));timer->object=a[0];timer->next=f->timers;f->timers=timer; }
        if(timer->armed) return 0; /* Windows 98 NdisSetTimer leaves an active timeout alone. */
        uint64_t now=ndis_execution_now(),delta=(uint64_t)a[1]*1000u;
        timer->function=t[1];timer->context=t[2];timer->due=delta>UINT64_MAX-now?UINT64_MAX:now+delta;timer->armed=true;
        uint32_t marker=a[0];if(!write_guest(n,a[0],&marker,4)) { fault(n,"ndis-vxd-timer-object");return NDIS_FM_FAILURE; }return 0;
    }
    if(number==0x0d && count==2) {
        for(struct fmn_timer *t=f->timers;t;t=t->next) if(t->object==a[0]) {
            t->armed=false;
            if(t->token && n->nt.ops.cancel && n->nt.ops.cancel(n->nt.ops.context,t->token)) t->token=0;
        }
        uint32_t zero=0;uint8_t cancelled=1;
        if(!write_guest(n,a[0],&zero,4) || !write_guest(n,a[1],&cancelled,1)) fault(n,"ndis-vxd-timer-cancel");return 0;
    }
    if(number==0x0e && count==1) {
        if(n->services.stall && !n->services.stall(n->services.context,a[0])) return 0;
        fault(n,"ndis-vxd-stall-unqualified");return NDIS_FM_FAILURE;
    }
    if(number==0x0f && count==10) {
        uint32_t value=NDIS_FM_FAILURE;bool adapter=ndis_fullmac_has_adapter(&f->engine,a[2]);
        if(adapter && a[1] && executable(n,a[3]) && (!a[5] || executable(n,a[5])) && a[6]==a[7] && a[6]>0 && a[6]<16 && a[8]<=1 && a[9]<=1) {
            struct ndis_native_isr e={.isr=a[3],.dpc=a[5],.context=a[4],.object=a[1],.service=true,.fullmac=true,
                .shared=a[8]!=0,.latched=a[9]!=0,.line=(uint8_t)a[6],.dirql=(uint8_t)(27u-a[6])};
            uint32_t record[5]={0,a[4],a[3],a[5],a[1]};
            if(!write_guest(n,a[1],record,sizeof(record))) { fault(n,"ndis-vxd-interrupt-object");return NDIS_FM_FAILURE; }
            if(ndis_native_irq_connect(n,&e)) value=NDIS_FM_SUCCESS;
        }
        if(!write_guest(n,a[0],&value,4)) fault(n,"ndis-vxd-interrupt-status");return 0;
    }
    if(number==0x10 && count==1) {
        if(n->host.irql) { fault(n,"ndis-vxd-remove-interrupt-irql");return NDIS_FM_FAILURE; }
        if(!interrupt_owned(n,a[0])) { fault(n,"ndis-vxd-interrupt-owner");return NDIS_FM_FAILURE; }
        if(ndis_native_irq_disconnect(n,true,a[0])) { uint32_t zero=0;(void)write_guest(n,a[0]+16,&zero,4);return 0; }
        if(!n->host.depth || n->host.depth>=NDIS_HOST_DEPTH || f->inline_call[n->host.depth-1].active) return NDIS_FM_FAILURE;
        unsigned d=n->host.depth-1;f->inline_call[d].object=a[0];f->inline_call[d].active=true;
        f->inline_call[d].wait_irq=true;f->inline_call[d].irql=n->host.irql;return NDIS_FM_PENDING;
    }
    if(number==0x11 && count==3) {
        if(!interrupt_owned(n,a[0]) || !executable(n,a[1]) || !n->host.depth || n->host.depth>=NDIS_HOST_DEPTH) return NDIS_FM_FAILURE;
        unsigned d=n->host.depth-1;uint32_t token=0;
        if(n->host.synchronized || n->host.irql>n->host.dirql || f->inline_call[d].token || n->miniport.call[d].active) return NDIS_FM_FAILURE;
        if(!ndis_native_enqueue(n,NDIS_HOST_INLINE,a[1],1,a+2,ndis_execution_now(),&token)) return NDIS_FM_RESOURCES;
        f->inline_call[d].token=token;f->inline_call[d].active=true;f->inline_call[d].irql=n->host.irql;
        f->inline_call[d].direct=true;f->inline_call[d].sync=true;n->host.inline_token[d]=token;n->host.synchronized=true;n->host.irql=n->host.dirql;
        return NDIS_FM_PENDING;
    }
    fault(n,"ndis-vxd-platform-arguments");return NDIS_FM_FAILURE;
}
static void timers_poll(struct ndis_fullmac_native *f)
{
    struct ndis_native *n=f->native;
    for(struct fmn_timer *t=f->timers;t && ndis_host_live(&n->host);t=t->next) {
        if(t->token) { uint32_t ignored;if(result(n,t->token,&ignored)) t->token=0; }
        if(t->armed && !t->token && ndis_execution_now()>=t->due) {
            uint32_t args[4]={0,t->context,0,0};
            if(!enqueue(n,NDIS_HOST_DPC,t->function,4,args,&t->token)) continue;
            t->armed=false;uint32_t zero=0;if(!write_guest(n,t->object,&zero,4)) fault(n,"ndis-vxd-timer-object");
        }
    }
}
int ndis_native_fullmac_init(struct ndis_native *n)
{
    if(!n || !n->host.image) return 0;
    uint32_t entry,exit;
    if(!vxd_routines(n->host.image->pe.image,n->host.image->pe.size,&entry,&exit)) return 1;
    if(n->fullmac || !n->nt.ops.store) return 0;
    struct ndis_fullmac_native *f=store(n,0,0,sizeof(*f));if(!f) return 0;memset(f,0,sizeof(*f));
    f->native=n;f->entry=n->host.image->pe.base+entry;f->exit=n->host.image->pe.base+exit;
    struct ndis_fullmac_ops ops={.context=n,.read=read_guest,.write=write_guest,.alloc=allocate,.free=release,.store=store,
        .executable=executable,.enqueue=enqueue,.result=result,.fault=fault,.complete=complete,.resources=resources,
        .adapter=registered,.receive=receive,.receive_complete=receive_complete,.status=status,.service=platform_service};
    if(!ndis_fullmac_init(&f->engine,&ops,n->host.generation)) { (void)store(n,f,sizeof(*f),0);return 0; }
    n->fullmac=f;n->ndis.fullmac=&f->engine;
    n->binding.lower=(struct ndis_bind_lower_ops){lower_applies,lower_open,lower_close,lower_send,lower_request,lower_reset};
    char name[NDIS_BIND_NAME];ndis_native_device_name(n,name);uint32_t bytes=(uint32_t)strlen(name);
    f->name=allocate(n,8+bytes+1);f->request=allocate(n,sizeof(struct ndis_request32));f->buffer=allocate(n,NDIS_CONTROL_BYTES+8);
    uint8_t str[8];pe_put16(str,(uint16_t)bytes);pe_put16(str+2,(uint16_t)(bytes+1));pe_put32(str+4,f->name+8);
    if(!f->name || !f->request || !f->buffer || !write_guest(n,f->name,str,8) || !write_guest(n,f->name+8,name,bytes+1)) {
        ndis_native_fullmac_release(n);return 0;
    }
    return 1;
}
int ndis_native_fullmac_start(struct ndis_native *n,uint32_t driver,uint32_t path)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || f->phase!=FMN_READY || !ndis_host_live(&n->host)) return 0;
    uint32_t args[2]={driver,path};f->driver=driver;
    if(!enqueue(n,NDIS_HOST_LIFECYCLE,f->entry,2,args,&f->entry_token)) return 0;
    f->phase=FMN_ENTRY;n->miniport.state=NDIS_MP_ENTRY;return 1;
}
static void transmit(struct ndis_fullmac_native *f)
{
    struct ndis_native *n=f->native;struct ndis_ring_shared *s=&n->channel.shared->tx;
    uint32_t published=__atomic_load_n(&s->published,__ATOMIC_ACQUIRE);
    if(published-f->tx_consumed>NDIS_RING_SLOTS) { fault(n,"ndis-fullmac-tx-cursor");return; }
    while(f->tx_consumed!=published) {
        unsigned i=0;while(i<NDIS_RING_SLOTS && f->tx[i].live) i++;if(i==NDIS_RING_SLOTS) return;
        struct ndis_ring_descriptor d=s->descriptor[f->tx_consumed%NDIS_RING_SLOTS];
        if(d.generation!=n->host.generation || d.slot>=NDIS_RING_SLOTS || !d.token || d.length<14 || d.length>NDIS_ETH_FRAME ||
           d.offset!=offsetof(struct ndis_ring_shared,frames)+d.slot*NDIS_RING_STRIDE) { fault(n,"ndis-fullmac-tx-descriptor");return; }
        f->tx[i].packet=allocate(n,NDIS_PACKET_BYTES);f->tx[i].buffer=allocate(n,d.length);f->tx[i].descriptor=allocate(n,16);
        if(!f->tx[i].packet || !f->tx[i].buffer || !f->tx[i].descriptor) { packet_release(f,i);return; }
        uint32_t packet[8]={1,d.length,f->tx[i].descriptor,f->tx[i].descriptor,0,1,0,1};
        uint32_t buffer[4]={0,f->tx[i].buffer,0,d.length};
        if(!write_guest(n,f->tx[i].packet,packet,sizeof(packet)) || !write_guest(n,f->tx[i].descriptor,buffer,sizeof(buffer)) ||
           !write_guest(n,f->tx[i].buffer,s->frames[d.slot],d.length)) { fault(n,"ndis-fullmac-tx-buffer");return; }
        f->tx[i].slot=d.slot;f->tx[i].token=d.token;f->tx[i].live=true;
        uint32_t answer=ndis_fullmac_send(&f->engine,f->binding,f->tx[i].packet,TX_COOKIE|i);
        if(answer!=NDIS_FM_PENDING) { packet_release(f,i);return; }
        f->tx_consumed++;
    }
}
void ndis_native_fullmac_poll(struct ndis_native *n)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || !ndis_host_live(&n->host)) return;
    if(f->shutting) { (void)ndis_native_fullmac_shutdown(n);return; }
    timers_poll(f);
    ndis_fullmac_poll(&f->engine);
    if(!f->engine.live) return;
    if(f->phase==FMN_ENTRY) {
        uint32_t value;if(!result(n,f->entry_token,&value)) return;f->entry_token=0;
        f->mac=ndis_fullmac_mac(&f->engine,0);
        if(value || !f->mac) { failed(f,value?value:NDIS_FM_BAD_CHARACTERISTICS,true);return; }
        f->phase=FMN_ADD;n->miniport.state=NDIS_MP_INITIALIZING;
        if(ndis_fullmac_add(&f->engine,f->mac,n->miniport.config,f->name,0)!=NDIS_FM_PENDING) failed(f,NDIS_FM_FAILURE,false);
    } else if(f->phase==FMN_QUERY && ndis_fullmac_idle(&f->engine)) {
        /* MACs for other media remain available to protocols on that
         * medium. They do not inherit an Ethernet address/filter contract
         * or enter the native Ethernet ring/ARP path. The control open
         * retains an empty packet filter; protocols own their own opens. */
        if(f->query==3 && n->miniport.medium>2) f->query=5;
        if(f->query==7 && n->miniport.medium) f->query=sizeof(queries)/sizeof(queries[0]);
        if(f->query==sizeof(queries)/sizeof(queries[0])) {
            running(f);
            return;
        }
        uint32_t v=f->query==6?(n->miniport.medium?0:9):n->miniport.mtu;
        uint32_t oid=queries[f->query].oid;
        if(f->query==3 || f->query==4) oid+=n->miniport.medium*0x01000000u;
        if(!request_start(f,queries[f->query].set,oid,queries[f->query].set?&v:0,queries[f->query].bytes,f->query)) failed(f,NDIS_FM_RESOURCES,false);
    } else if(f->phase==FMN_RUNNING && !f->stopping && !n->miniport.medium) transmit(f);
    if(f->stopping) (void)ndis_native_fullmac_halt(n);
}
int ndis_native_fullmac_halt(struct ndis_native *n)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || !ndis_host_live(&n->host)) return -1;
    if(f->shutting) return f->shutdown_done?1:0;
    if(f->phase==FMN_STOPPED) return 1;
    f->stopping=true;n->miniport.state=NDIS_MP_HALTING;
    if(f->published) {
        (void)ndis_bind_adapter_running(&n->binding,0,false);
        if(!ndis_bind_adapter_quiet(&n->binding,0)) return 0;
        if(!ndis_bind_adapter_remove(&n->binding,0)) return 0;
        f->published=false;n->miniport.engine_adapter=-1;
    }
    if(f->phase==FMN_RUNNING || f->phase==FMN_FAILED || f->phase==FMN_READY) {
        if(!ndis_fullmac_idle(&f->engine)) return 0;
        if(f->binding) {
            if(ndis_fullmac_close(&f->engine,f->binding,0)!=NDIS_FM_PENDING) return -1;
            f->phase=FMN_CLOSE;return 0;
        }
        f->phase=FMN_REMOVE;
    }
    if(f->phase==FMN_REMOVE && ndis_fullmac_idle(&f->engine)) {
        f->adapter=ndis_fullmac_adapter(&f->engine,0);
        if(f->adapter) return ndis_fullmac_remove(&f->engine,f->adapter,0)==NDIS_FM_PENDING?0:-1;
        f->phase=FMN_UNLOAD;
    }
    if(f->phase==FMN_UNLOAD && ndis_fullmac_idle(&f->engine)) {
        for(struct fmn_timer *t=f->timers;t;t=t->next) if(t->armed || t->token) {
            fault(n,"ndis-fullmac-unloaded-timer");return -1;
        }
        f->mac=ndis_fullmac_mac(&f->engine,0);
        if(f->mac) return ndis_fullmac_unload(&f->engine,f->mac,0)==NDIS_FM_PENDING?0:-1;
        f->phase=FMN_EXIT;
    }
    if(f->phase==FMN_EXIT) {
        if(!f->exit_token) {
            uint32_t arg=f->driver;if(!enqueue(n,NDIS_HOST_LIFECYCLE,f->exit,1,&arg,&f->exit_token)) return 0;
        }
        uint32_t ignored;if(!result(n,f->exit_token,&ignored)) return 0;
        f->exit_token=0;f->phase=FMN_STOPPED;n->miniport.state=NDIS_MP_STOPPED;n->miniport.halted=true;link_report(f,false);return 1;
    }
    return f->phase==FMN_FAILED?-1:0;
}
int ndis_native_fullmac_shutdown(struct ndis_native *n)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || !ndis_host_live(&n->host) || f->stopping) return -1;
    if(f->shutdown_done) return 1;
    f->shutting=true;n->miniport.state=NDIS_MP_SHUTTING;link_report(f,false);
    ndis_fullmac_poll(&f->engine);
    if(!f->engine.live) return -1;
    if(!ndis_fullmac_idle(&f->engine)) return 0;
    bool pending=false;
    for(struct fmn_adapter *s=f->shutdown;s;s=s->next) {
        if(s->token) {
            uint32_t ignored;if(!result(n,s->token,&ignored)) { pending=true;continue; }
            s->token=0;s->done=true;
        }
        if(s->done || !s->function) continue;
        if(!enqueue(n,NDIS_HOST_LIFECYCLE,s->function,1,&s->context,&s->token)) return 0;
        pending=true;
    }
    if(pending) return 0;
    f->shutdown_done=true;n->miniport.state=NDIS_MP_STOPPED;n->miniport.halted=false;return 1;
}
int ndis_native_fullmac_oid(struct ndis_native *n,bool set,uint32_t oid,const void *in,uint32_t bytes)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || f->phase!=FMN_RUNNING || f->stopping || f->control_pending || bytes>NDIS_CONTROL_BYTES) return 0;
    if(!ndis_fullmac_idle(&f->engine)) return 0;
    if(!request_start(f,set,oid,in,bytes,CONTROL_COOKIE)) return 0;
    f->control_pending=true;n->miniport.control.live=true;n->miniport.control.completed=false;
    n->miniport.control.set=set;n->miniport.control.oid=oid;n->miniport.control.bytes=bytes;
    n->miniport.control_buffer=f->buffer;return 1;
}
int ndis_native_fullmac_admin(struct ndis_native *n,bool enabled)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;
    if(!f || f->phase!=FMN_RUNNING || f->stopping || f->shutting || !ndis_host_live(&n->host)) return -1;
    if(enabled) {
        if(!f->published && n->binding.live) running(f);
        return ndis_host_live(&n->host)?1:-1;
    }
    if(f->published) {
        (void)ndis_bind_adapter_running(&n->binding,0,false);
        if(!ndis_bind_adapter_quiet(&n->binding,0)) return 0;
        if(!ndis_bind_adapter_remove(&n->binding,0)) return 0;
        f->published=false;n->miniport.engine_adapter=-1;
    }
    return ndis_fullmac_idle(&f->engine)?1:0;
}
void ndis_native_fullmac_release(struct ndis_native *n)
{
    struct ndis_fullmac_native *f=n?n->fullmac:0;if(!f) return;
    n->ndis.fullmac=0;
    ndis_fullmac_stop(&f->engine);
    while(f->packets) foreign_packet_free(f,f->packets);
    while(f->opens) foreign_open_free(f,f->opens);
    memset(&n->binding.lower,0,sizeof(n->binding.lower));
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) packet_release(f,i);
    if(f->rx.packet) (void)release(n,f->rx.packet);if(f->rx.buffer) (void)release(n,f->rx.buffer);
    if(f->rx.descriptor) (void)release(n,f->rx.descriptor);
    while(f->timers) { struct fmn_timer *t=f->timers;f->timers=t->next;(void)store(n,t,sizeof(*t),0); }
    while(f->shutdown) { struct fmn_adapter *s=f->shutdown;f->shutdown=s->next;(void)store(n,s,sizeof(*s),0); }
    if(f->name) (void)release(n,f->name);if(f->request) (void)release(n,f->request);if(f->buffer) (void)release(n,f->buffer);
    (void)store(n,f,sizeof(*f),0);n->fullmac=0;
}
bool ndis_native_fullmac_inline(const struct ndis_native *n)
{
    return n && n->fullmac && n->host.depth && n->host.depth<=NDIS_HOST_DEPTH &&
        n->fullmac->inline_call[n->host.depth-1].active;
}
int ndis_native_fullmac_park(struct ndis_native *n,struct trap_frame *tf)
{
    if(!ndis_native_fullmac_inline(n)) return 0;
    unsigned d=n->host.depth-1;
    if(n->fullmac->inline_call[d].parked) return 0;
    n->fullmac->inline_call[d].frame=*tf;n->fullmac->inline_call[d].parked=true;return 1;
}
int ndis_native_fullmac_resume(struct ndis_native *n,struct trap_frame *tf)
{
    if(!ndis_native_fullmac_inline(n)) return 0;
    struct ndis_fullmac_native *f=n->fullmac;unsigned d=n->host.depth-1;
    if(!f->inline_call[d].parked) return 0;
    if(f->inline_call[d].wait_irq) {
        if(!ndis_native_irq_disconnect(n,true,f->inline_call[d].object)) return -1;
        uint32_t zero=0;(void)write_guest(n,f->inline_call[d].object+16,&zero,4);
        *tf=f->inline_call[d].frame;tf->eax=0;memset(&f->inline_call[d],0,sizeof(f->inline_call[d]));return 1;
    }
    uint32_t value;
    if(!ndis_native_take_result(n,n->host.generation,f->inline_call[d].token,&value)) return -1;
    *tf=f->inline_call[d].frame;n->host.irql=f->inline_call[d].irql;n->host.inline_token[d]=0;
    if(f->inline_call[d].direct) {
        if(f->inline_call[d].registration && value==NDIS_FM_SUCCESS)
            value=resources_dma(n,f->inline_call[d].registration,f->inline_call[d].object);
        tf->eax=f->inline_call[d].registration?
            ndis_fullmac_register_complete(&f->engine,f->inline_call[d].registration,value):!!value;
        if(f->inline_call[d].sync) n->host.synchronized=false;
        memset(&f->inline_call[d],0,sizeof(f->inline_call[d]));return 1;
    }
    f->inline_call[d].value=value;f->inline_call[d].ready=true;f->inline_call[d].active=false;f->inline_call[d].parked=false;
    ndis_fullmac_poll(&f->engine);return f->engine.live?1:-1;
}
