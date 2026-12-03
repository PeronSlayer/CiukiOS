/* Asynchronous NDIS5 upper edge; no foreign function is called in the kernel.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "miniport.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <stddef.h>
_Static_assert(sizeof(struct ndis_chars32)==124,"NDIS51 characteristics");
_Static_assert(offsetof(struct ndis_chars32,return_packet)==60,"NDIS30 characteristics");
_Static_assert(offsetof(struct ndis_chars32,co)==72,"NDIS40 characteristics");
_Static_assert(offsetof(struct ndis_chars32,cancel_send)==96,"NDIS50 characteristics");
_Static_assert(offsetof(struct ndis_packet32,oob)==30,"NDIS packet OOB offset field");
_Static_assert(offsetof(struct ndis_packet32,time_to_send)==72,"NDIS packet OOB");
_Static_assert(offsetof(struct ndis_packet32,status)==100,"NDIS packet status");
_Static_assert(offsetof(struct ndis_block32,send_complete)==236,"NDIS macro send slot");
_Static_assert(offsetof(struct ndis_block32,eth_receive)==356,"NDIS macro Ethernet slot");
_Static_assert(offsetof(struct ndis_block32,query_complete)==392,"NDIS macro OID slot");
static bool live(struct ndis_miniport *m)
{ return m && m->nt && ndis_host_live(m->nt->host) && m->generation==m->nt->host->generation && m->state!=NDIS_MP_FAILED; }
static uint64_t now(struct ndis_miniport *m) { return m->nt->ops.now(m->nt->ops.context)/10; }
static uint64_t after(struct ndis_miniport *m,uint64_t delta)
{ uint64_t t=now(m);return delta>UINT64_MAX-t?UINT64_MAX:t+delta; }
void ndis_mp_fault(struct ndis_miniport *m,const char *why)
{
    if(!m || m->state==NDIS_MP_FAILED) return;
    m->state=NDIS_MP_FAILED;m->carrier=false;
    if(m->ops.link) m->ops.link(m->ops.context,false);
    ndis_channel_stop(m->channel,-1);
    ndis_host_stop(m->nt->host,why,0,0,now(m));
    /* Pending packets, MDLs and OID storage remain owned until idle proof. */
}
static int rd(struct ndis_miniport *m,uint32_t at,void *out,uint32_t bytes)
{
    if(!live(m) || !bytes || at<0x10000 || at>=0xc0000000 || bytes>0xc0000000-at ||
       !m->nt->ops.read(m->nt->ops.context,at,out,bytes)) { ndis_mp_fault(m,"ndis-read");return 0; }
    return 1;
}
static int wr(struct ndis_miniport *m,uint32_t at,const void *in,uint32_t bytes)
{
    if(!live(m) || !bytes || at<0x10000 || at>=0xc0000000 || bytes>0xc0000000-at ||
       !m->nt->ops.write(m->nt->ops.context,at,in,bytes)) { ndis_mp_fault(m,"ndis-write");return 0; }
    return 1;
}
static uint32_t alloc(struct ndis_miniport *m,uint32_t bytes)
{ return ndis_nt_pool(m->nt,0,bytes,0x7369644e); }
static int enqueue(struct ndis_miniport *m,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *a,uint32_t *token)
{ return live(m) && fn && m->ops.enqueue(m->ops.context,kind,fn,argc,a,token); }
int ndis_mp_inline(struct ndis_miniport *m,uint32_t fn,unsigned argc,const uint32_t *args,bool sync)
{
    if(!live(m) || !m->nt->host->depth || m->nt->host->depth>=NDIS_HOST_DEPTH) return 0;
    struct ndis_user_host *h=m->nt->host;unsigned d=h->depth-1;
    if(m->call[d].active || h->synchronized || (sync && h->irql>h->dirql)) return 0;
    m->call[d].irql=h->irql;m->call[d].sync=sync;
    if(!enqueue(m,NDIS_HOST_INLINE,fn,argc,args,&m->call[d].token)) return 0;
    h->inline_token[d]=m->call[d].token;m->call[d].active=true;
    if(sync) { h->synchronized=true;h->irql=h->dirql; }
    return 1;
}
int ndis_mp_inline_callback(struct ndis_miniport *m,uint32_t fn,const uint32_t args[2])
{
    if(!live(m) || !fn || !m->nt->host->depth || m->nt->host->depth>=NDIS_HOST_DEPTH) return 0;
    struct ndis_user_host *h=m->nt->host;unsigned d=h->depth-1;
    if(m->call[d].active || h->synchronized || h->irql>2) return 0;
    m->call[d].irql=h->irql;m->call[d].sync=false;m->call[d].callback=true;
    if(!enqueue(m,NDIS_HOST_INLINE,fn,2,args,&m->call[d].token)) { m->call[d].callback=false;return 0; }
    h->inline_token[d]=m->call[d].token;m->call[d].active=true;h->irql=2;   /* DISPATCH_LEVEL */
    return 1;
}
int ndis_mp_park(struct ndis_miniport *m,struct trap_frame *tf)
{
    if(!live(m) || !m->nt->host->depth) return 0;
    unsigned d=m->nt->host->depth-1;
    if(!m->call[d].active || m->call[d].parked) return 0;
    m->call[d].frame=*tf;m->call[d].parked=true;return 1;
}
int ndis_mp_resume(struct ndis_miniport *m,struct trap_frame *tf)
{
    if(!live(m) || !m->nt->host->depth) return 0;
    struct ndis_user_host *h=m->nt->host;unsigned d=h->depth-1;
    if(!m->call[d].active || !m->call[d].parked) return 0;
    uint32_t result;
    if(!m->ops.result(m->ops.context,m->call[d].token,&result)) return -1;
    *tf=m->call[d].frame;h->inline_token[d]=0;m->call[d].active=false;
    if(m->call[d].callback) {                                           /* round 32 (agent H) */
        m->call[d].callback=false;h->irql=m->call[d].irql;tf->eax=NDIS_SUCCESS;
    } else if(m->call[d].sync) {
        h->irql=m->call[d].irql;h->synchronized=false;tf->eax=!!result;
    } else {
        if(result==NDIS_PENDING) m->transfer.pending=true;
        else if(m->transfer.completed || !rd(m,m->scratch+28,&m->transfer.transferred,4)) {
            ndis_mp_fault(m,"ndis-transfer-result");return -1;
        } else { m->transfer.status=result;m->transfer.completed=true; }
        m->transfer.context=0;tf->eax=0; /* VOID indication */
    }
    return 1;
}
static void record(struct ndis_miniport *m,const char *s) { if(m->ops.record) m->ops.record(m->ops.context,s); }
/* fx-ndis round 30: only the miniport that feeds the netif reports its link
 * to it; protocols get status indications through the engine. */
static void link_report(struct ndis_miniport *m,bool carrier) { if(m->netif) m->ops.link(m->ops.context,carrier); }
static bool bound(struct ndis_miniport *m)
{ return m->engine && m->engine_adapter>=0 && ndis_bind_adapter_opens(m->engine,(unsigned)m->engine_adapter)>0; }
static bool published(struct ndis_miniport *m) { return m->engine && m->engine_adapter>=0; }
static void engine_status(struct ndis_miniport *m,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete)
{ if(bound(m)) (void)ndis_bind_status(m->engine,(unsigned)m->engine_adapter,status,buffer,bytes,complete); }
int ndis_mp_init(struct ndis_miniport *m,struct ndis_nt_runtime *nt,struct ndis_channel *channel,const struct ndis_mp_ops *ops)
{
    if(!m || !nt || !ndis_host_live(nt->host) || !channel || !channel->live || !ops ||
       !ops->enqueue || !ops->result || !ops->interrupt || !ops->link || !ops->record) return 0;
    *m=(struct ndis_miniport){.nt=nt,.channel=channel,.ops=*ops,.generation=nt->host->generation,.serialized=true,
                              .engine_adapter=-1,.netif=true,.interface_type=5,.irda_tx_bofs=48,.irda_tx_turnaround=10000};
    m->adapter=alloc(m,sizeof(struct ndis_block32));m->scratch=alloc(m,256);
    m->control_buffer=alloc(m,NDIS_CONTROL_BYTES+8);m->wrapper=alloc(m,8);m->config=alloc(m,8);
    if(!m->adapter || !m->scratch || !m->control_buffer || !m->wrapper || !m->config) return 0;
    struct ndis_block32 block={0};block.filter[0]=m->adapter;
    uint32_t data[2]={m->generation,m->adapter};
    return wr(m,m->adapter,&block,sizeof(block)) && wr(m,m->wrapper,data,8) && wr(m,m->config,data,8);
}
int ndis_mp_start(struct ndis_miniport *m,uint32_t driver,uint32_t path)
{
    if(!live(m) || m->state!=NDIS_MP_NEW || !driver || !path) return 0;
    uint32_t a[2]={driver,path};m->state=NDIS_MP_ENTRY;m->driver_object=driver;
    if(!enqueue(m,NDIS_HOST_LIFECYCLE,m->nt->host->image->pe.base+m->nt->host->image->pe.entry,2,a,&m->lifecycle)) {
        ndis_mp_fault(m,"ndis-entry-queue");return 0;
    }
    record(m,"entry-queued");return 1;
}
int ndis_mp_medium(struct ndis_miniport *m,uint32_t medium)
{
    if(!live(m) || (m->state!=NDIS_MP_NEW && m->state!=NDIS_MP_REGISTERED) ||
       (medium!=0 && medium!=NDIS_MEDIUM_IRDA)) return 0;
    if(medium==NDIS_MEDIUM_IRDA && !ndis_channel_irda(m->channel)) return 0;
    m->medium=medium;
    return wr(m,m->adapter+offsetof(struct ndis_block32,medium),&medium,4);
}
int ndis_mp_driver_start(struct ndis_miniport *m,uint32_t entry,uint32_t driver,uint32_t path)
{
    if(!live(m) || m->state!=NDIS_MP_NEW || !entry || !driver || !path || !m->nt->host->image ||
       !ntimage_executable(m->nt->host->image,entry)) return 0;
    uint32_t a[2]={driver,path};
    m->state=NDIS_MP_ENTRY;m->driver_object=driver;m->hold_initialize=true;m->netif=false;
    if(!enqueue(m,NDIS_HOST_LIFECYCLE,entry,2,a,&m->lifecycle)) { ndis_mp_fault(m,"ndis-driver-entry-queue");return 0; }
    record(m,"driver-entry-queued");return 1;
}
int ndis_mp_initialize(struct ndis_miniport *m)
{
    if(!live(m) || m->state!=NDIS_MP_REGISTERED || !m->entry_done || m->lifecycle) return 0;
    uint32_t init[3]={NDIS_FAILURE,UINT32_MAX,m->medium};
    if(!wr(m,m->scratch,init,12)) return 0;
    uint32_t a[6]={m->scratch,m->scratch+4,m->scratch+8,1,m->adapter,m->config};
    m->state=NDIS_MP_INITIALIZING;
    if(!enqueue(m,NDIS_HOST_LIFECYCLE,m->chars.initialize,6,a,&m->lifecycle)) { ndis_mp_fault(m,"ndis-init-queue");return 0; }
    record(m,"initialize-queued");return 1;
}
uint32_t ndis_mp_register(struct ndis_miniport *m,uint32_t address,uint32_t bytes)
{
    if(!live(m) || m->state!=NDIS_MP_ENTRY || bytes<8 || bytes>sizeof(m->chars)) return NDIS_FAILURE;
    struct ndis_chars32 c={0};
    if(!rd(m,address,&c,8)) return NDIS_FAILURE;
    unsigned expected=c.major==3 && !c.minor?60u:c.major==4 && !c.minor?72u:
        c.major==5 && c.minor<=1?(c.minor?124u:96u):0;
    if(!expected || bytes<expected) return NDIS_NOT_SUPPORTED;
    uint8_t major=c.major,minor=c.minor;
    if(!rd(m,address,&c,expected)) return NDIS_FAILURE;
    if(c.major!=major || c.minor!=minor || c.reserved || c.filler ||
       !c.initialize || !c.halt || !c.query || !c.set || !c.reset || (!c.send && !c.send_packets) ||
       (!c.return_packet && !c.transfer) || (c.major==5 && c.minor && (!c.pnp || !c.shutdown))) return NDIS_NOT_SUPPORTED;
    for(unsigned i=0;i<6;i++) if(c.co[i]) return NDIS_NOT_SUPPORTED;
    for(unsigned i=0;i<4;i++) if(c.reserved51[i]) return NDIS_NOT_SUPPORTED;
    const uint8_t *p=(const uint8_t *)&c;
    for(unsigned off=8;off<(expected==124u?108u:expected);off+=4) {
        uint32_t fn=pe_u32(p+off);
        if(fn && !ntimage_executable(m->nt->host->image,fn)) return NDIS_FAILURE;
    }
    m->chars=c;m->state=NDIS_MP_REGISTERED;record(m,"registered");return NDIS_SUCCESS;
}
int ndis_mp_attributes(struct ndis_miniport *m,uint32_t context,uint32_t hang,uint32_t flags,uint32_t bus)
{
    /* PCI, no intermediate/CO/power/timeout bypass. Accept safe-buffer APIs,
     * surprise-remove declaration and NOT_CO_NDIS; power stays host-disabled. */
    const uint32_t allowed=NDIS_BUS_MASTER|NDIS_DESERIALIZE|0x100u|0x200u|0x400u;
    /* Round 30: an IM virtual miniport declares NDIS_ATTRIBUTE_INTERMEDIATE_
     * DRIVER (0x10) with the timeout bypasses (0x1, 0x2), NO_HALT_ON_SUSPEND
     * (0x40) and SURPRISE_REMOVE_OK (0x80) and NdisInterfaceInternal, as the
     * DDK's passthru sample does; it has no hardware, so no bus mastering. */
    const uint32_t layered=NDIS_DESERIALIZE|0x1u|0x2u|0x10u|0x40u|0x80u|0x100u|0x200u;
    if(!live(m) || m->state!=NDIS_MP_INITIALIZING || m->attributes_set || !context ||
       (m->virtual_adapter?(bus>15 || (flags&~layered)):
        ((m->isa_interrupt?(bus!=1 && bus!=14):bus!=5) || (flags&~allowed))) ||
       (m->chars.major==3 && (flags&NDIS_DESERIALIZE)) || hang>3600) return 0;
    uint8_t probe;
    if(!rd(m,context,&probe,1)) return 0;
    m->context=context;m->attributes=flags;m->serialized=!(flags&NDIS_DESERIALIZE);
    m->interface_type=bus;
    m->hang_seconds=hang<2?2:hang&~1u;m->attributes_set=true;
    return wr(m,m->adapter+offsetof(struct ndis_block32,adapter_context),&context,4);
}
int ndis_mp_irq(struct ndis_miniport *m,uint32_t object,uint32_t vector,uint32_t level,bool isr,bool shared,uint32_t mode)
{
    if(!live(m) || !m->attributes_set || m->interrupt_object || !object || vector!=level ||
       !vector || vector!=m->raw_irq || vector>=16 || !m->chars.handle_irq ||
       (isr && !m->chars.isr) || (!isr && (!m->isa_interrupt || shared)) ||
       (m->isa_interrupt?(mode!=(unsigned)m->isa_latched):(!shared || mode!=0))) return 0;
    /* The backend checks exact owned raw IRQ and registry sharing. */
    uint8_t zero[80]={0};
    if(!wr(m,object,zero,sizeof(zero))) return 0;
    bool was=m->interrupt_shared;m->interrupt_shared=shared;
    if(!m->ops.interrupt(m->ops.context,true,isr?m->chars.isr:0,m->chars.handle_irq)) { m->interrupt_shared=was;return 0; }
    m->interrupt_object=object;record(m,"interrupt-registered");return 1;
}
uint32_t ndis_mp_packet_alloc(struct ndis_miniport *m,uint32_t pool,unsigned protocol_bytes)
{
    if(!live(m) || protocol_bytes>128) return 0;
    uint32_t bytes=NDIS_PACKET_BYTES+(protocol_bytes>16?protocol_bytes-16:0)+NDIS_PACKET_STACK_BYTES;
    uint32_t at=alloc(m,bytes);if(!at) return 0;
    uint8_t data[304+NDIS_PACKET_STACK_BYTES]={0};struct ndis_packet32 *p=(struct ndis_packet32 *)(void *)data;
    p->pool=pool;p->oob=(uint16_t)((56+protocol_bytes+7)&~7u);
    if(p->oob<72) p->oob=72;
    p->packet_flags=0xc0; /* NDIS-owned descriptor and allocated OOB */
    if(!wr(m,at,data,bytes)) return 0;return at;
}
int ndis_mp_packet_free(struct ndis_miniport *m,uint32_t packet)
{
    if(!live(m)) return 0;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if((m->tx[i].live && m->tx[i].packet==packet) ||
        (m->returns[i].live && m->returns[i].packet==packet)) return 0;
    if(m->transfer.live && m->transfer.packet==packet) return 0;
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS;i++) if(m->ptx[i].live && m->ptx[i].packet==packet) return 0;
    for(unsigned i=0;i<NDIS_MP_HELD;i++) if(m->held[i].live && m->held[i].packet==packet) return 0;
    return ndis_nt_free(m->nt,packet);
}
uint32_t ndis_mp_packet_stack(struct ndis_miniport *m,uint32_t packet,bool driver_object)
{
    if(!live(m) || !packet) return 0;
    bool owned=driver_object || (m->transfer.live && m->transfer.packet==packet);
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if((m->tx[i].live && m->tx[i].packet==packet) ||
        (m->returns[i].live && m->returns[i].packet==packet)) owned=true;
    const struct ndis_nt_allocation *a=ndis_nt_allocation_at(m->nt,packet);
    if(a && !a->host && a->bytes>=NDIS_PACKET_BYTES+NDIS_PACKET_STACK_BYTES)
        return owned?packet+a->bytes-NDIS_PACKET_STACK_BYTES:0;
    return 0;
}
/* Round 30: the control slot carries the host's own requests (startup,
 * counters, power) in control_buffer with a tail canary, or one protocol's
 * NdisRequest with the protocol's own buffer (control_protocol). */
static int oid_submit(struct ndis_miniport *m,bool set,uint32_t oid,uint32_t va,uint32_t bytes,bool protocol)
{
    uint32_t zero[2]={0};
    if(!wr(m,m->scratch+16,zero,8)) return 0;
    m->control.oid=oid;m->control.bytes=bytes;m->control.set=set;m->control.live=true;
    m->control.pending=m->control.completed=false;
    m->request_due=after(m,m->virtual_adapter?NDIS_MP_VIRTUAL_BOUND_US:500000);
    m->control_protocol=protocol;m->control_va=va;
    uint32_t a[6]={m->context,oid,va,bytes,m->scratch+16,m->scratch+20};
    if(!enqueue(m,NDIS_HOST_DPC,set?m->chars.set:m->chars.query,6,a,&m->control.callback)) {
        m->control.live=false;m->control_protocol=false;return 0;
    }
    return 1;
}
int ndis_mp_oid(struct ndis_miniport *m,bool set,uint32_t oid,const void *buffer,uint32_t bytes)
{
    if(!live(m) || m->control.live || bytes>NDIS_CONTROL_BYTES ||
       (m->state!=NDIS_MP_RUNNING && m->state!=NDIS_MP_CONFIGURING)) return 0;
    uint32_t tail[2]={0x4e444953,0xa55a3cc3};
    if((bytes && buffer && !wr(m,m->control_buffer,buffer,bytes)) ||
       !wr(m,m->control_buffer+bytes,tail,8)) return 0;
    return oid_submit(m,set,oid,m->control_buffer,bytes,false);
}
int ndis_mp_oid_complete(struct ndis_miniport *m,bool set,uint32_t status)
{
    if(!live(m) || !m->control.live || m->control.set!=set || m->control.completed || status==NDIS_PENDING) return 0;
    m->control.status=status;m->control.completed=true;return 1;
}
int ndis_mp_irda_speed(struct ndis_miniport *m,uint32_t speed)
{
    if(!live(m) || m->medium!=NDIS_MEDIUM_IRDA || m->state!=NDIS_MP_RUNNING) return -1;
    bool supported=false;for(unsigned i=0;i<m->irda_speed_count;i++) if(m->irda_speeds[i]==speed) supported=true;
    if(!supported) return -1;
    if(m->control.live || m->irda_speed_pending || m->power_phase || m->lifecycle) return 0;
    m->irda_speed_target=speed;m->irda_speed_error=0;
    if(!ndis_mp_oid(m,true,OID_IRDA_LINK_SPEED,&speed,4)) return -1;
    m->irda_speed_pending=true;return 1;
}
static int control_result(struct ndis_miniport *m)
{
    if(!m->control.live) return 0;
    uint32_t result;
    if(m->control.callback) {
        if(!m->ops.result(m->ops.context,m->control.callback,&result)) return 0;
        m->control.callback=0;
        if(result==NDIS_PENDING) m->control.pending=true;
        else {
            if(m->control.completed) { ndis_mp_fault(m,"ndis-oid-double-result");return -1; }
            m->control.status=result;m->control.completed=true;
        }
    }
    if(!m->control.completed) {
        if(now(m)>=m->request_due) ndis_mp_fault(m,"ndis-oid-timeout");return 0;
    }
    uint32_t counts[2],tail[2]={0x4e444953,0xa55a3cc3};
    if(!rd(m,m->scratch+16,counts,8) ||
       (!m->control_protocol && !rd(m,m->control_buffer+m->control.bytes,tail,8))) return -1;
    if(counts[0]>m->control.bytes || tail[0]!=0x4e444953 || tail[1]!=0xa55a3cc3) {
        ndis_mp_fault(m,"ndis-oid-bounds");return -1;
    }
    m->control.written=counts[0];m->control.needed=counts[1];m->control.live=false;return 1;
}
/* Mandatory capability discovery, then directed+broadcast filter and lookahead.
 * Optional OIDs are queried only if advertised; unsupported is never zero. */
static const uint32_t startup[]={0x00010101,0x00010102,0x00010103,0x00010104,
    0x00010106,0x00010111,0x00010105,0x01010101,0x01010102,0x01010104,
    0x00010107,0x00010114,0x00010113,0x0001010c,0x0001010d,0x00010115,
    0x00010116,0x0001010f,0x0001010e,0x00010110,0x01010103};
static const uint32_t irda_startup[]={0x10101,0x10102,0x10103,0x10104,
    OID_IRDA_TURNAROUND_TIME,OID_IRDA_SUPPORTED_SPEEDS,OID_IRDA_LINK_SPEED,
    OID_IRDA_MEDIA_BUSY,OID_IRDA_EXTRA_RCV_BOFS};
static bool has_oid(struct ndis_miniport *m,uint32_t oid)
{ for(unsigned i=0;i<m->supported_count;i++) if(m->supported[i]==oid) return true;return false; }
/* NDIS5 PnP OIDs (ntddndis.h). Never Halt on a reversible transition. */
bool ndis_mp_power_ready(struct ndis_miniport *m)
{
    return live(m) && m->state == NDIS_MP_RUNNING &&
        has_oid(m, 0xfd010102u) && has_oid(m, 0xfd010103u);
}
int ndis_mp_power(struct ndis_miniport *m, bool suspend)
{
    if (!ndis_mp_power_ready(m)) return -ENOTSUP;
    if (suspend && m->power_error) return m->power_error;
    if (suspend) {
        if (m->power_phase == 4) return 0;
        if (!m->power_phase) { m->power_phase = 1; m->tx_blocked = true; }
    } else {
        if (!m->power_phase) return 0;
        if (m->power_phase != 5) {
            if (m->control.live) return -EAGAIN;
            m->power_error = 0;
            uint32_t state = 1; /* NdisDeviceStateD0 */
            if (!ndis_mp_oid(m, true, 0xfd010102u, &state, 4)) return -EIO;
            m->power_phase = 5;
        }
    }
    return -EAGAIN;
}
static void power_poll(struct ndis_miniport *m, int done)
{
    uint32_t state = 4; /* NdisDeviceStateD3 */
    if (m->power_phase == 1) {
        if (m->control.live || m->hang_token || m->transfer.live) return;
        for (unsigned i = 0; i < NDIS_RING_SLOTS; i++)
            if (m->tx[i].live || m->returns[i].live) return;
        for (unsigned i = 0; i < NDIS_MP_PROTOCOL_SENDS; i++)
            if (m->ptx[i].live) return;
        if (m->preq.live || m->reset_wanted) return;
        if (!ndis_mp_oid(m, false, 0xfd010103u, &state, 4)) { m->power_error = -EIO; return; }
        m->power_phase = 2;
    } else if (done && (m->power_phase == 2 || m->power_phase == 3 || m->power_phase == 5)) {
        if (m->control.status != NDIS_SUCCESS) { m->power_error = -EIO; return; }
        if (m->power_phase == 2) {
            if (!ndis_mp_oid(m, true, 0xfd010102u, &state, 4)) { m->power_error = -EIO; return; }
            m->power_phase = 3;
        } else if (m->power_phase == 3) m->power_phase = 4;
        else {
            m->power_phase = 0; m->tx_blocked = false;
            m->hang_due = after(m, (uint64_t)m->hang_seconds * 1000000);
            m->counter_due = after(m, 1000000);
        }
    }
}
static int startup_result(struct ndis_miniport *m)
{
    uint32_t oid=m->control.oid,value=0;unsigned bytes=m->control.written;
    if(m->control.status!=NDIS_SUCCESS) return 0;
    if(m->control.set) return bytes==m->control.bytes;
    if(oid==0x00010101) {
        if(!bytes || (bytes&3) || bytes>sizeof(m->supported) || !rd(m,m->control_buffer,m->supported,bytes)) return 0;
        m->supported_count=bytes/4;return 1;
    }
    if(m->medium==NDIS_MEDIUM_IRDA) {
        if(oid==OID_IRDA_SUPPORTED_SPEEDS) {
            if(!bytes || (bytes&3) || bytes>sizeof(m->irda_speeds) || !rd(m,m->control_buffer,m->irda_speeds,bytes)) return 0;
            m->irda_speed_count=bytes/4;bool initial=false;
            for(unsigned i=0;i<m->irda_speed_count;i++) {
                if(!m->irda_speeds[i]) return 0;
                if(m->irda_speeds[i]==9600) initial=true;
            }
            return initial;
        }
        if(bytes!=4 || !rd(m,m->control_buffer,&value,4)) return 0;
        switch(oid) {
        case 0x10102:case 0x10103:return value==NDIS_MEDIUM_IRDA;
        case 0x10104:return value==0;
        case OID_IRDA_TURNAROUND_TIME:m->irda_turnaround=value;return value<=10000;
        case OID_IRDA_EXTRA_RCV_BOFS:m->irda_bofs=value;return value<=48;
        default:return 1;
        }
    }
    if(oid==0x01010101 || oid==0x01010102) {
        uint8_t mac[6];if(bytes!=6 || !rd(m,m->control_buffer,mac,6) || (mac[0]&1)) return 0;
        unsigned any=0;for(unsigned i=0;i<6;i++) any|=mac[i];if(!any) return 0;
        memcpy(oid==0x01010101?m->permanent:m->address,mac,6);return 1;
    }
    if(oid==0x00010110) return bytes==2; /* DRIVER_VERSION */
    if(oid==0x0001010d) return bytes>0 && bytes<=NDIS_CONTROL_BYTES; /* description */
    if(bytes<4 || !rd(m,m->control_buffer,&value,4)) return 0;
    switch(oid) {
    case 0x00010102:case 0x00010103:case 0x00010104:return value==0;
    case 0x00010106:m->mtu=value;return value==1500;
    case 0x00010111:m->total=value;return value==1514;
    case 0x00010105:m->lookahead=value<1500?value:1500;return value<=65535 && (value>=1500 || m->chars.transfer);
    case 0x01010104:m->multicast_limit=value;return value<=4096;
    case 0x00010107:m->link_speed=value;break;
    case 0x00010113:m->mac_options=value;break;
    case 0x00010114:if(value>1) return 0;m->carrier=!value;break;
    case 0x00010115:m->max_sends=value;return value>0;
    default:break;
    }
    return bytes==4;
}
static int packet_chain(struct ndis_miniport *m,uint32_t address,uint8_t *out,unsigned *length,uint32_t *status)
{
    struct ndis_packet32 p;
    const struct ndis_nt_allocation *a=ndis_nt_allocation_at(m->nt,address);
    uint32_t allocation_bytes=a?a->bytes:0;
    if(!rd(m,address,&p,56) || p.oob<56 || p.oob>512 || address>UINT32_MAX-p.oob-32 ||
       (uint32_t)p.oob+32>allocation_bytes ||
       !rd(m,address+p.oob+28,status,4)) return 0;
    uint32_t next=p.head,seen[32];unsigned count=0,total=0;
    while(next) {
        if(count==32) return 0;
        for(unsigned j=0;j<count;j++) if(seen[j]==next) return 0;
        seen[count++]=next;struct ndis_nt_mdl32 b;
        if(!rd(m,next,&b,sizeof(b)) || b.size<28 || b.offset>=4096 || (b.start&4095) ||
           b.start>UINT32_MAX-b.offset || b.mapped!=b.start+b.offset ||
           b.bytes>NDIS_RING_FRAME-total || !b.bytes || !rd(m,b.mapped,out+total,b.bytes)) return 0;
        bool owned=false;
        for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(m->nt->mdl[j].live && m->nt->mdl[j].address==next &&
            m->nt->mdl[j].buffer==b.mapped && b.bytes<=m->nt->mdl[j].bytes) owned=true;
        if(!owned) return 0;
        total+=b.bytes;next=b.next;
    }
    if(total<(m->medium==NDIS_MEDIUM_IRDA?2u:14u) || total>(m->medium==NDIS_MEDIUM_IRDA?NDIS_RING_FRAME:NDIS_ETH_FRAME) || !count || seen[count-1]!=p.tail ||
       (p.valid && (p.total!=total || p.count!=count))) return 0;
    /* Reject 802.1Q tags; offloads/jumbos are never enabled. */
    if(m->medium!=NDIS_MEDIUM_IRDA && ((out[12]==0x81 && out[13]==0) || (out[12]==0x88 && out[13]==0xa8))) return 0;
    *length=total;return 1;
}
static int publish_rx(struct ndis_miniport *m,const uint8_t *frame,unsigned length)
{
    struct ndis_ring_shared *s=&m->channel->shared->rx;
    unsigned slot=NDIS_RING_SLOTS;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) {
        uint32_t credit=__atomic_load_n(&m->channel->shared->rx_credit[i],__ATOMIC_ACQUIRE);
        if(credit && credit!=m->rx_credit[i]) { slot=i;break; }
    }
    if(slot==NDIS_RING_SLOTS) return 0;
    uint32_t token=__atomic_load_n(&m->channel->shared->rx_credit[slot],__ATOMIC_ACQUIRE);
    memcpy(s->frames[slot],frame,length);
    s->descriptor[m->rx_published%NDIS_RING_SLOTS]=(struct ndis_ring_descriptor){m->generation,token,slot,
        offsetof(struct ndis_ring_shared,frames)+slot*NDIS_RING_STRIDE,length};
    m->rx_credit[slot]=token;
    __atomic_store_n(&s->published,++m->rx_published,__ATOMIC_RELEASE);
    return ndis_channel_doorbell(m->channel,m->generation);
}
/* fx-ndis round 30: a frame the host copied (a lookahead indication, or a
 * transfer it completed) goes to the netif when this miniport feeds it and
 * to the bound protocols as a one-shot host packet with status RESOURCES,
 * which the engine copies before the indication returns (protocols see it
 * through ProtocolReceive; NdisTransferData copies from that copy). Pool
 * exhaustion drops the frame for the protocols, as a full ring does. */
static int indicate_copy(struct ndis_miniport *m,const uint8_t *frame,unsigned length)
{
    if(!bound(m)) return 1;
    uint32_t packet=ndis_mp_packet_alloc(m,0,16),buffer=alloc(m,length),mdl=0;int ok=1;
    if(packet && buffer && wr(m,buffer,frame,length) && (mdl=ndis_nt_mdl(m->nt,buffer,length))!=0) {
        struct ndis_packet32 p={.head=mdl,.tail=mdl,.count=1,.physical_count=1,.total=length,.valid=1,
            .packet_flags=0xc0,.oob=72,.header_size=14,.status=NDIS_RESOURCES};
        ok=wr(m,packet,&p,sizeof(p)) && ndis_bind_indicate_packets_ex(m->engine,(unsigned)m->engine_adapter,&packet,1,1);
    } else ok=live(m);
    if(mdl && !ndis_nt_free_mdl(m->nt,mdl)) ok=0;
    if(buffer && !ndis_nt_free(m->nt,buffer)) ok=0;
    if(packet && !ndis_nt_free(m->nt,packet)) ok=0;
    if(!ok && live(m)) ndis_mp_fault(m,"ndis-protocol-indicate");
    return ok;
}
static int deliver(struct ndis_miniport *m,const uint8_t *frame,unsigned length)
{
    if(m->netif) (void)publish_rx(m,frame,length);   /* copied drop on bounded backpressure */
    return indicate_copy(m,frame,length);
}
int ndis_mp_receive(struct ndis_miniport *m,const uint32_t *packets,unsigned count)
{
    if(!live(m) || m->state!=NDIS_MP_RUNNING || !packets || !count || count>NDIS_RING_SLOTS) return 0;
    uint8_t *frame=m->receive_frame;
    /* Round 30: with protocols bound, the packets are indicated to them as
     * NDIS does (ReactOS 0.4.15 miniport.c MiniIndicateReceivePacket): a
     * SUCCESS packet of a miniport with MiniportReturnPacket is held until
     * the protocols' last NdisReturnPackets, then given back through
     * MiniportReturnPacket (NdisReturnPackets); any other packet is the
     * miniport's again when the indication returns (RESOURCES, copied). */
    const bool up=bound(m);uint32_t indicated[NDIS_RING_SLOTS];unsigned n=0;uint64_t copy=0;
    for(unsigned i=0;i<count;i++) {
        unsigned length;uint32_t status;
        for(unsigned j=0;j<i;j++) if(packets[j]==packets[i]) return 0;
        for(unsigned j=0;j<NDIS_RING_SLOTS;j++) if(m->returns[j].live && m->returns[j].packet==packets[i]) return 0;
        for(unsigned j=0;j<NDIS_MP_HELD;j++) if(m->held[j].live && m->held[j].packet==packets[i]) return 0;
        if(!packet_chain(m,packets[i],frame,&length,&status) || (status!=NDIS_SUCCESS && status!=NDIS_RESOURCES)) return 0;
        if(m->netif) (void)publish_rx(m,frame,length); /* copied drop on bounded backpressure */
        if(up) {
            bool hold=status==NDIS_SUCCESS && m->chars.return_packet;unsigned h=0;
            if(hold) { while(h<NDIS_MP_HELD && m->held[h].live) h++;hold=h<NDIS_MP_HELD; }
            if(hold) { m->held[h].packet=packets[i];m->held[h].live=true;m->held[h].returned=false; }
            else copy|=1ull<<n;
            indicated[n++]=packets[i];continue;
        }
        if(!m->serialized && status==NDIS_SUCCESS) {
            unsigned j=0;while(j<NDIS_RING_SLOTS && m->returns[j].live) j++;
            if(j==NDIS_RING_SLOTS || !m->chars.return_packet) return 0;
            uint32_t a[2]={m->context,packets[i]};
            m->returns[j].packet=packets[i];m->returns[j].live=true;
            if(!enqueue(m,NDIS_HOST_DPC,m->chars.return_packet,2,a,&m->returns[j].token)) return 0;
        }
        /* Serialized SUCCESS and all RESOURCES descriptors stay with miniport.
         * Copying synchronously means this host never requests serialized PENDING. */
    }
    if(n && !ndis_bind_indicate_packets_ex(m->engine,(unsigned)m->engine_adapter,indicated,n,copy)) {
        if(live(m)) ndis_mp_fault(m,"ndis-protocol-indicate");
        return 0;
    }
    return 1;
}
static int finish_tx(struct ndis_miniport *m,unsigned i,uint32_t status)
{
    struct ndis_mp_tx *t=&m->tx[i];
    if(!t->live || t->completed || status==NDIS_PENDING || status==NDIS_RESOURCES) return 0;
    t->completed=true;
    if(!ndis_channel_tx_complete(m->channel,m->generation,t->slot,t->token,status==NDIS_SUCCESS?0:-1)) return 0;
    m->tx_blocked=false;return 1;
}
int ndis_mp_send_complete(struct ndis_miniport *m,uint32_t packet,uint32_t status)
{
    if(!live(m)) return 0;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(m->tx[i].live && m->tx[i].packet==packet && m->tx[i].submitted)
        return finish_tx(m,i,status);
    /* Round 30: a protocol's packet; reported to the engine once the
     * miniport's send call has returned too (ptx_poll). */
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS;i++) {
        struct ndis_mp_ptx *t=&m->ptx[i];
        if(!t->live || t->packet!=packet || !t->submitted) continue;
        if(t->completed || status==NDIS_PENDING || status==NDIS_RESOURCES) return 0;
        t->completed=true;t->status=status;m->tx_blocked=false;return 1;
    }
    return 0;
}
int ndis_mp_send_resources(struct ndis_miniport *m)
{ if(!live(m) || !m->serialized) return 0;m->tx_blocked=false;return 1; }
static void release_tx(struct ndis_miniport *m,struct ndis_mp_tx *t)
{
    if(t->sg) {
        unsigned index=m->map_base+t->slot;                             /* round 32 (agent H): its own set */
        if(!ndis_nt_dma_complete(m->nt,index,m->generation,m->nt->dma[index].pin.ticket)) { ndis_mp_fault(m,"ndis-sg-unpin");return; }
        (void)ndis_nt_free(m->nt,t->sg);
    }
    uint32_t p=t->packet,b=t->buffer,mdl=t->mdl;
    if(!ndis_nt_free_mdl(m->nt,mdl) || !ndis_nt_free(m->nt,b)) { ndis_mp_fault(m,"ndis-tx-release");return; }
    t->live=false;
    if(!ndis_nt_free(m->nt,p)) ndis_mp_fault(m,"ndis-packet-release");
}
static int make_tx(struct ndis_miniport *m,unsigned slot,const struct ndis_ring_descriptor *d)
{
    struct ndis_mp_tx *t=&m->tx[slot];
    *t=(struct ndis_mp_tx){.slot=slot,.token=d->token,.deadline=after(m,1000000)};
    if(m->medium==NDIS_MEDIUM_IRDA) t->deadline=after(m,1000000u+(uint64_t)d->length*10000000u/9600u);
    t->packet=ndis_mp_packet_alloc(m,0,16);t->buffer=alloc(m,d->length);
    if(!t->packet || !t->buffer || !wr(m,t->buffer,m->channel->shared->tx.frames[slot],d->length)) return 0;
    t->mdl=ndis_nt_mdl(m->nt,t->buffer,d->length);if(!t->mdl) return 0;
    struct ndis_packet32 p={.head=t->mdl,.tail=t->mdl,.count=1,.physical_count=1,.total=d->length,
        .valid=1,.packet_flags=0xc0,.oob=72,.status=NDIS_PENDING};
    if(m->medium==NDIS_MEDIUM_IRDA) {
        /* Packet-private bytes 152..171 precede the SendPackets array at
         * 176. Metadata lives until final SendComplete, as the packet does. */
        struct ndis_irda_packet_info info={0,2,8,m->irda_tx_bofs,m->irda_tx_turnaround};
        p.header_size=2;p.media=t->packet+152;p.media_size=sizeof(info);p.packet_flags|=0x40;
        if(!wr(m,p.media,&info,sizeof(info))) return 0;
    }
    if(m->sg) {
        struct ndis_nt_segment segment;unsigned count=1;
        if(slot>=m->map_count ||
           !ndis_nt_dma_start(m->nt,m->map_base+slot,t->mdl,MM_PIN_TO_DEVICE,UINT32_MAX,1,0,NDIS_RING_FRAME,&segment,&count)) return 0;
        uint32_t list[6]={1,0,segment.physical,0,segment.bytes,0};
        t->sg=alloc(m,sizeof(list));
        if(!t->sg || !wr(m,t->sg,list,sizeof(list))) return 0;
        p.extension[5]=t->sg;
    }
    /* Metadata shares the unused extension tail: do not zero it after
         * writing it. */
    if(!wr(m,t->packet,&p,m->medium==NDIS_MEDIUM_IRDA?152u:sizeof(p))) return 0;
    t->live=true;return 1;
}
static void send_poll(struct ndis_miniport *m)
{
    /* One SG packet at a time follows NT5 SG resource ordering. Ordered
     * single-element arrays also preserve RESOURCES suffix ordering. */
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) {
        struct ndis_mp_tx *t=&m->tx[i];if(!t->live) continue;
        if(t->callback) {
            uint32_t result;if(!m->ops.result(m->ops.context,t->callback,&result)) continue;
            t->callback=0;
            if(m->serialized) {
                if(m->chars.send_packets && !rd(m,t->packet+100,&result,4)) return;
                if(t->completed) {
                    if(result!=NDIS_PENDING) { ndis_mp_fault(m,"ndis-send-double-result");return; }
                } else if(result==NDIS_RESOURCES) { t->submitted=false;t->resources=true;m->tx_blocked=true; }
                else if(result!=NDIS_PENDING && !finish_tx(m,i,result)) { ndis_mp_fault(m,"ndis-send-result");return; }
            }
        }
        if(t->completed && !t->callback) release_tx(m,t);
        else if(now(m)>=t->deadline) { ndis_mp_fault(m,"ndis-send-timeout");return; }
    }
    if(!live(m) || m->tx_blocked || !m->netif || m->netif_yield) return;
    struct ndis_ring_shared *s=&m->channel->shared->tx;
    uint32_t published=__atomic_load_n(&s->published,__ATOMIC_ACQUIRE);
    if(published-m->tx_consumed>NDIS_RING_SLOTS) { ndis_mp_fault(m,"ndis-tx-cursor");return; }
    /* Retry the oldest resource-rejected packet before later publications. */
    struct ndis_mp_tx *t=0;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(m->tx[i].live && !m->tx[i].submitted &&
        (!t || m->tx[i].token<t->token)) t=&m->tx[i];
    if(!t && published!=m->tx_consumed) {
        unsigned slot=m->tx_consumed%NDIS_RING_SLOTS;
        if(m->tx[slot].live) return;
        struct ndis_ring_descriptor d=s->descriptor[slot];
        if(d.generation!=m->generation || d.slot!=slot || !d.token ||
           d.length<(m->medium==NDIS_MEDIUM_IRDA?2u:60u) || d.length>(m->medium==NDIS_MEDIUM_IRDA?NDIS_RING_FRAME:NDIS_ETH_FRAME) ||
           d.offset!=offsetof(struct ndis_ring_shared,frames)+slot*NDIS_RING_STRIDE) { ndis_mp_fault(m,"ndis-tx-descriptor");return; }
        if(!make_tx(m,slot,&d)) { ndis_mp_fault(m,"ndis-tx-allocation");return; }
        t=&m->tx[slot];m->tx_consumed++;
    }
    if(!t) return;
    t->submitted=true;t->resources=false;
    uint32_t pending=NDIS_PENDING;
    if(!wr(m,t->packet+100,&pending,4)) return;
    uint32_t a[3]={m->context,t->packet,0};
    if(m->chars.send_packets) {
        if(!wr(m,t->packet+176,&t->packet,4)) return;
        a[1]=t->packet+176;a[2]=1;
    }
    if(!enqueue(m,NDIS_HOST_DPC,m->chars.send_packets?m->chars.send_packets:m->chars.send,3,a,&t->callback))
        ndis_mp_fault(m,"ndis-send-queue");
}
int ndis_mp_lookahead(struct ndis_miniport *m,uint32_t context,uint32_t header,unsigned header_bytes,
                       uint32_t lookahead,unsigned lookahead_bytes,unsigned packet_bytes)
{
    if(!live(m) || m->medium==NDIS_MEDIUM_IRDA || m->state!=NDIS_MP_RUNNING || header_bytes!=14 || packet_bytes>1500 ||
       lookahead_bytes>packet_bytes || m->transfer.live) return 0;
    uint8_t frame[NDIS_ETH_FRAME];
    if(!rd(m,header,frame,14) || (lookahead_bytes && !rd(m,lookahead,frame+14,lookahead_bytes))) return 0;
    if(lookahead_bytes==packet_bytes) return deliver(m,frame,packet_bytes+14);
    if(!m->chars.transfer || !packet_bytes) return 0;
    memset(&m->transfer,0,sizeof(m->transfer));
    m->transfer.packet=ndis_mp_packet_alloc(m,0,16);m->transfer.buffer=alloc(m,packet_bytes);
    if(!m->transfer.packet || !m->transfer.buffer) return 0;
    m->transfer.mdl=ndis_nt_mdl(m->nt,m->transfer.buffer,packet_bytes);
    if(!m->transfer.mdl) return 0;
    struct ndis_packet32 p={.head=m->transfer.mdl,.tail=m->transfer.mdl,.total=packet_bytes,
        .count=1,.valid=1,.packet_flags=0xc0,.oob=72};
    uint32_t zero=0;
    if(!wr(m,m->transfer.packet,&p,sizeof(p)) || !wr(m,m->scratch+28,&zero,4)) return 0;
    m->transfer.live=true;m->transfer.bytes=packet_bytes;m->transfer.context=context;
    memcpy(m->transfer.header,frame,14);
    uint32_t a[6]={m->transfer.packet,m->scratch+28,m->context,context,0,packet_bytes};
    if(!ndis_mp_inline(m,m->chars.transfer,6,a,false)) return 0;
    return 1; /* indication's syscall continuation waits for TransferData return */
}
int ndis_mp_transfer_complete(struct ndis_miniport *m,uint32_t packet,uint32_t status,unsigned transferred)
{
    if(!live(m) || !m->transfer.live || m->transfer.completed || packet!=m->transfer.packet || status==NDIS_PENDING) return 0;
    m->transfer.completed=true;m->transfer.status=status;m->transfer.transferred=transferred;return 1;
}
static void transfer_poll(struct ndis_miniport *m)
{
    if(!m->transfer.live || !m->transfer.completed || m->transfer.context) return;
    if(m->transfer.transferred>m->transfer.bytes) { ndis_mp_fault(m,"ndis-transfer-overrun");return; }
    if(m->transfer.status==NDIS_SUCCESS && m->transfer.transferred==m->transfer.bytes) {
        uint8_t frame[NDIS_ETH_FRAME];memcpy(frame,m->transfer.header,14);
        if(!rd(m,m->transfer.buffer,frame+14,m->transfer.bytes)) return;
        if(!deliver(m,frame,m->transfer.bytes+14)) return;
    }
    /* A short or failed completion is a drop, never an uninitialized frame. */
    if(!ndis_nt_free_mdl(m->nt,m->transfer.mdl) || !ndis_nt_free(m->nt,m->transfer.buffer)) {
        ndis_mp_fault(m,"ndis-transfer-release");return;
    }
    uint32_t packet=m->transfer.packet;m->transfer.live=false;
    if(!ndis_nt_free(m->nt,packet)) ndis_mp_fault(m,"ndis-transfer-packet-release");
}
int ndis_mp_reset(struct ndis_miniport *m)
{
    if(!live(m) || m->state!=NDIS_MP_RUNNING || m->control.live || m->lifecycle) return 0;
    uint32_t a[2]={m->scratch+24,m->context},zero=0;
    if(!wr(m,m->scratch+24,&zero,4)) return 0;
    /* Round 30: bound protocols see NDIS_STATUS_RESET_START first (ReactOS
     * 0.4.15 miniport.c MiniReset). */
    engine_status(m,NDIS_STATUS_RESET_START,0,0,false);engine_status(m,0,0,0,true);
    if(!live(m)) return 0;
    m->state=NDIS_MP_RESETTING;m->reset_pending=m->reset_completed=false;m->request_due=after(m,10000000);
    if(!enqueue(m,NDIS_HOST_LIFECYCLE,m->chars.reset,2,a,&m->lifecycle)) return 0;
    record(m,"reset-queued");return 1;
}
int ndis_mp_reset_complete(struct ndis_miniport *m,uint32_t status,bool addressing)
{
    if(!live(m) || m->state!=NDIS_MP_RESETTING || m->reset_completed || status==NDIS_PENDING) return 0;
    m->reset_result=status;m->addressing_reset=addressing;m->reset_completed=true;return 1;
}
int ndis_mp_halt(struct ndis_miniport *m)
{
    if(!live(m) || m->state!=NDIS_MP_RUNNING || m->control.live || m->lifecycle) return 0;
    /* Round 30: the protocols bound to the adapter are unbound first
     * (ProtocolUnbindAdapter for each open, as NDIS does before
     * MiniportHalt); the halt waits until every open is closed and their
     * sends, requests and held packets came back. */
    if(published(m)) {
        if(!ndis_bind_adapter_running(m->engine,(unsigned)m->engine_adapter,false) && live(m)) {
            ndis_mp_fault(m,"ndis-protocol-unbind");return 0;
        }
        if(!ndis_bind_adapter_quiet(m->engine,(unsigned)m->engine_adapter) || !ndis_mp_protocol_idle(m)) return 0;
    }
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(m->tx[i].live || m->returns[i].live) return 0;
    if(m->transfer.live) return 0;
    m->state=NDIS_MP_HALTING;uint32_t a[1]={m->context};
    return enqueue(m,NDIS_HOST_LIFECYCLE,m->chars.halt,1,a,&m->lifecycle);
}
/* NdisMRemoveMiniport (NDIS 5.1; Microsoft "NdisMRemoveMiniport"): the
 * miniport reports an unrecoverable hardware failure; NDIS halts the adapter
 * (MiniportHalt) and Windows reports the device as failed. The request is
 * recorded here; installed.c's worker halts the adapter through the same
 * clean stop as a service stop (never inside the miniport's call) and
 * reports it in Device Manager. Not a fault: the next boot starts the
 * adapter again, as Windows does. */
int ndis_mp_remove(struct ndis_miniport *m)
{
    if(!live(m)) return 0;
    if(!m->remove_requested) { m->remove_requested=true;record(m,"remove-requested"); }
    return 1;
}
int ndis_mp_shutdown(struct ndis_miniport *m)
{
    if(!live(m) || m->state!=NDIS_MP_RUNNING || m->lifecycle || m->control.live) return 0;
    bool v51=m->chars.major==5 && m->chars.minor==1;
    uint32_t fn=v51?m->chars.shutdown:m->shutdown;
    uint32_t context=v51?m->context:m->shutdown_context;
    if(!fn || !enqueue(m,NDIS_HOST_LIFECYCLE,fn,1,&context,&m->lifecycle)) return 0;
    m->state=NDIS_MP_SHUTTING;return 1;
}
void ndis_mp_status_buffer(struct ndis_miniport *m,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete)
{
    if(live(m) && m->medium==NDIS_MEDIUM_IRDA && !complete) {
        /* DDK NDIS_STATUS_MEDIA_BUSY and NDIS_STATUS_LINK_SPEED_CHANGE.
         * Physical activity is not a connected Ethernet carrier. */
        if(status==0x40010011u) m->irda_busy=true;
        if(status==0x40010013u && bytes==4) {
            uint32_t speed;if(!rd(m,buffer,&speed,4)) return;m->link_speed=speed;
        }
    }
    ndis_mp_status(m,status,complete);
    if(live(m)) engine_status(m,status,buffer,bytes,complete);
}
void ndis_mp_status(struct ndis_miniport *m,uint32_t status,bool complete)
{
    if(!live(m)) return;
    if(complete) {
        if(m->status_pending) { m->carrier=m->status_carrier;link_report(m,m->carrier);m->status_pending=false; }
    } else if(status==0x4001000bu || status==0x4001000cu) {
        m->status_pending=true;m->status_carrier=status==0x4001000bu;
    }
}
int ndis_mp_allocate_complete(struct ndis_miniport *m,uint32_t va,uint32_t pa_record,uint32_t length,uint32_t context)
{
    unsigned j=0;while(j<NDIS_RING_SLOTS && m->allocations[j].live) j++;
    if(!live(m) || j==NDIS_RING_SLOTS || !m->chars.allocate_complete) return 0;
    uint32_t a[5]={m->context,va,pa_record,length,context};
    if(!enqueue(m,NDIS_HOST_DPC,m->chars.allocate_complete,5,a,&m->allocations[j].token)) return 0;
    m->allocations[j].record=pa_record;m->allocations[j].live=true;return 1;
}
static void return_poll(struct ndis_miniport *);
static void ptx_poll(struct ndis_miniport *);
static void preq_poll(struct ndis_miniport *);
static void reset_try(struct ndis_miniport *);
void ndis_mp_poll(struct ndis_miniport *m)
{
    if(!live(m)) return;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(m->allocations[i].live) {
        uint32_t ignored;
        if(m->ops.result(m->ops.context,m->allocations[i].token,&ignored)) {
            m->allocations[i].live=false;
            if(!ndis_nt_free(m->nt,m->allocations[i].record)) { ndis_mp_fault(m,"ndis-allocate-complete-record");return; }
        }
    }
    if(m->lifecycle) {
        uint32_t result;if(!m->ops.result(m->ops.context,m->lifecycle,&result)) return;
        m->lifecycle=0;
        if(m->hold_initialize && (m->state==NDIS_MP_ENTRY || (m->state==NDIS_MP_REGISTERED && result!=NDIS_SUCCESS))) {
            m->state=NDIS_MP_STOPPED;m->entry_failed=true;m->entry_status=result;record(m,"entry-failed-child-problem");return;
        }
        if(m->state==NDIS_MP_REGISTERED) {
            if(result!=NDIS_SUCCESS) { ndis_mp_fault(m,"ndis-driver-entry-failed");return; }
            m->entry_done=true;
            if(m->hold_initialize) { record(m,"entry-returned");return; }   /* round 27: AddDevice and START first */
            (void)ndis_mp_initialize(m);return;
        }
        if(m->state==NDIS_MP_INITIALIZING) {
            uint32_t selected;
            if(result!=NDIS_SUCCESS || !m->attributes_set || !rd(m,m->scratch+4,&selected,4) || selected) {
                if(m->hold_initialize && result!=NDIS_SUCCESS) {
                    m->state=NDIS_MP_STOPPED;m->init_failed=true;m->carrier=false;
                    record(m,"initialize-failed-child-problem");return;
                }
                ndis_mp_fault(m,"ndis-initialize-failed");return;
            }
            m->state=NDIS_MP_CONFIGURING;m->startup_oid=0;record(m,"initialized");
        } else if(m->state==NDIS_MP_RESETTING) {
            if(result==NDIS_PENDING) m->reset_pending=true;
            else {
                uint32_t addressing;
                if(m->reset_completed || !rd(m,m->scratch+24,&addressing,4) || addressing>1) { ndis_mp_fault(m,"ndis-reset-result");return; }
                m->reset_result=result;m->addressing_reset=addressing;m->reset_completed=true;
            }
        } else if(m->state==NDIS_MP_HALTING || m->state==NDIS_MP_SHUTTING) {
            bool shutdown=m->state==NDIS_MP_SHUTTING;
            m->state=NDIS_MP_STOPPED;m->halted=!shutdown;m->carrier=false;link_report(m,false);
            record(m,shutdown?"shutdown-retained":"halted-retained");return; /* Neither is an idle proof. */
        } else { ndis_mp_fault(m,"ndis-entry-without-registration");return; }
    }
    if(m->state==NDIS_MP_RESETTING) {
        if(m->reset_completed) {
            if(m->reset_result!=NDIS_SUCCESS) { ndis_mp_fault(m,"ndis-reset-failed");return; }
            m->state=m->addressing_reset?NDIS_MP_CONFIGURING:NDIS_MP_RUNNING;
            m->startup_oid=m->addressing_reset && m->medium!=NDIS_MEDIUM_IRDA?16:0;record(m,"reset-complete");
            /* Round 30: RESET_END, then the requesting protocol's
             * ResetComplete (ReactOS 0.4.15 miniport.c MiniResetComplete). */
            engine_status(m,NDIS_STATUS_RESET_END,0,0,false);engine_status(m,0,0,0,true);
            if(m->reset_protocol && published(m)) {
                m->reset_protocol=false;
                (void)ndis_bind_reset_complete(m->engine,(unsigned)m->engine_adapter,NDIS_SUCCESS);
            }
            if(!live(m)) return;
        } else if(now(m)>=m->request_due) ndis_mp_fault(m,"ndis-reset-timeout");
        return;
    }
    bool had_control=m->control.live;
    int done=control_result(m);
    if(!live(m)) return;
    if(done>0 && m->irda_speed_pending) {
        m->irda_speed_pending=false;
        m->irda_speed_error=m->control.status==NDIS_SUCCESS?0:-EIO;
        if(!m->irda_speed_error) m->link_speed=m->irda_speed_target;
        done=0;had_control=false;
    }
    /* Round 30: a protocol's request completes to the engine
     * (ProtocolRequestComplete with BytesWritten/BytesNeeded). */
    if(done>0 && m->control_protocol) {
        m->control_protocol=false;done=0;had_control=false;
        if(published(m)) (void)ndis_bind_request_complete(m->engine,(unsigned)m->engine_adapter,m->control.status,
                                                          m->control.written,m->control.needed);
        if(!live(m)) return;
    }
    if(m->state==NDIS_MP_CONFIGURING) {
        if(had_control && !done) return;
        if(done && !startup_result(m)) { ndis_mp_fault(m,"ndis-mandatory-oid");return; }
        if(m->medium==NDIS_MEDIUM_IRDA) while(m->startup_oid<sizeof(irda_startup)/sizeof(irda_startup[0])) {
            unsigned i=m->startup_oid++;uint32_t oid=irda_startup[i];
            if(i==8 && !has_oid(m,oid)) continue;
            /* IrLAP starts at 9600 bps and rearms media-busy detection.
             * No Ethernet address/filter/lookahead OID is sent. */
            bool set=i==6 || i==7;uint32_t value=i==6?9600:0;
            unsigned bytes=i==0?NDIS_CONTROL_BYTES:i==5?sizeof(m->irda_speeds):4;
            if(i==6) m->link_speed=9600;
            if(!ndis_mp_oid(m,set,oid,set?&value:0,bytes)) ndis_mp_fault(m,"ndis-irda-startup-queue");
            return;
        }
        while(m->medium!=NDIS_MEDIUM_IRDA && m->startup_oid<sizeof(startup)/sizeof(startup[0])) {
            unsigned i=m->startup_oid++;uint32_t oid=startup[i],value=0;bool set=i==17 || i==18 || i==20;
            if(i>=13 && !has_oid(m,oid) && !set) continue;
            if(i==17) value=m->lookahead;
            if(i==18) { value=9;m->filter=value; }
            uint32_t bytes=i==0?NDIS_CONTROL_BYTES:i==7 || i==8?6:i==14?256:i==19?2:i==20?0:4;
            if(!ndis_mp_oid(m,set,oid,set?&value:0,bytes)) ndis_mp_fault(m,"ndis-startup-oid-queue");
            return;
        }
        m->state=NDIS_MP_RUNNING;m->hang_due=after(m,(uint64_t)m->hang_seconds*1000000);m->counter_due=after(m,1000000);
        link_report(m,m->carrier);record(m,"running");
    }
    if(m->state!=NDIS_MP_RUNNING) return;
    if(done && m->counter_request) {
        unsigned i=(m->counter_next+4)%5;
        if(m->control.status==NDIS_SUCCESS) {
            uint32_t value[2]={0};unsigned bytes=m->control.written;
            if((bytes!=4 && bytes!=8) || !rd(m,m->control_buffer,value,bytes)) { ndis_mp_fault(m,"ndis-counter-width");return; }
            m->counters[i]=value[0]|(uint64_t)value[1]<<32;m->counter_width[i]=(uint8_t)bytes;
        }
        m->counter_request=false;
    }
    transfer_poll(m);
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(m->returns[i].live) {
        uint32_t ignored;
        if(m->ops.result(m->ops.context,m->returns[i].token,&ignored)) m->returns[i].live=false;
    }
    return_poll(m);
    if(!live(m)) return;
    if (m->power_phase) {
        if (m->power_phase == 1 && m->hang_token) {
            uint32_t hung;
            if (m->ops.result(m->ops.context,m->hang_token,&hung)) {
                m->hang_token=0;
                if (hung) { m->power_error=-EBUSY; return; }
            }
        }
        if (m->power_phase == 1) { send_poll(m);ptx_poll(m); } /* retire only: tx_blocked */
        power_poll(m, done);
        return;
    }
    if(m->hang_token) {
        uint32_t hung;
        if(m->ops.result(m->ops.context,m->hang_token,&hung)) {
            m->hang_token=0;
            if(hung && !ndis_mp_reset(m)) ndis_mp_fault(m,"ndis-hang-reset-busy");
        }
    } else if(m->chars.check_hang && now(m)>=m->hang_due) {
        uint32_t a[1]={m->context};m->hang_due=after(m,(uint64_t)m->hang_seconds*1000000);
        if(!enqueue(m,NDIS_HOST_DPC,m->chars.check_hang,1,a,&m->hang_token)) ndis_mp_fault(m,"ndis-hang-queue");
    }
    if(m->state==NDIS_MP_RUNNING) send_poll(m);
    if(live(m) && m->state==NDIS_MP_RUNNING) ptx_poll(m);
    if(live(m)) preq_poll(m);
    if(live(m)) reset_try(m);
    if(!live(m) || m->state!=NDIS_MP_RUNNING) return;
    if(m->admin_disabled || m->admin_transition) return;
    if(live(m) && !m->control.live && !m->counter_request && now(m)>=m->counter_due) {
        unsigned i=m->counter_next;m->counter_next=(i+1)%5;m->counter_due=after(m,200000);
        uint32_t oid=0x00020101u+i;
        if(has_oid(m,oid)) m->counter_request=ndis_mp_oid(m,false,oid,0,8)!=0;
    }
}

/* ---- fx-ndis round 30: the lower edge protocols see ----
 * Sources: ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c (MiniReset,
 * MiniResetComplete, MiniIndicateReceivePacket, NdisReturnPackets,
 * MiniDoRequest) and protocol.c (ProSend, ProRequest, ProReset). The
 * miniport's handlers are queued calls, as for the host's own traffic. */
static uint32_t packet_status_at(struct ndis_miniport *m,uint32_t packet)
{
    uint16_t oob=0;
    if(!rd(m,packet+30,&oob,2)) return 0;
    if(oob<56 || oob>512) { ndis_mp_fault(m,"ndis-protocol-packet");return 0; }
    return packet+oob+28u;
}
static void ptx_submit(struct ndis_miniport *m,unsigned i)
{
    struct ndis_mp_ptx *t=&m->ptx[i];
    uint32_t at=packet_status_at(m,t->packet),pending=NDIS_PENDING;
    if(!at || !wr(m,at,&pending,4)) return;
    t->submitted=true;t->callback=0;
    t->deadline=after(m,m->virtual_adapter?NDIS_MP_VIRTUAL_BOUND_US:1000000);
    if(m->medium==NDIS_MEDIUM_IRDA) {
        struct ndis_packet32 p;if(!rd(m,t->packet,&p,56)) return;
        if(p.total>NDIS_RING_FRAME) { ndis_mp_fault(m,"ndis-irda-send-length");return; }
        t->deadline=after(m,1000000u+(uint64_t)p.total*10000000u/9600u);
    }
    uint32_t a[3]={m->context,t->packet,0};
    if(m->chars.send_packets) {
        if(!wr(m,t->array,&t->packet,4)) return;
        a[1]=t->array;a[2]=1;
    }
    if(!enqueue(m,NDIS_HOST_DPC,m->chars.send_packets?m->chars.send_packets:m->chars.send,3,a,&t->callback))
        ndis_mp_fault(m,"ndis-protocol-send-queue");
}
static void ptx_poll(struct ndis_miniport *m)
{
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS && live(m);i++) {
        struct ndis_mp_ptx *t=&m->ptx[i];
        if(!t->live || !t->submitted) continue;
        if(t->callback) {
            uint32_t result;
            if(m->ops.result(m->ops.context,t->callback,&result)) {
                t->callback=0;
                if(m->serialized) {
                    if(m->chars.send_packets) {
                        uint32_t at=packet_status_at(m,t->packet);
                        if(!at || !rd(m,at,&result,4)) return;
                    }
                    if(t->completed) {
                        if(result!=NDIS_PENDING) { ndis_mp_fault(m,"ndis-protocol-send-double-result");return; }
                    } else if(result==NDIS_RESOURCES) { t->submitted=false;m->tx_blocked=true;continue; }
                    else if(result!=NDIS_PENDING) { t->completed=true;t->status=result; }
                }
            }
        }
        if(t->completed && !t->callback) {
            uint32_t packet=t->packet,status=t->status,array=t->array;
            *t=(struct ndis_mp_ptx){.array=array};
            if(published(m)) (void)ndis_bind_send_complete(m->engine,(unsigned)m->engine_adapter,packet,status);
            continue;
        }
        if(now(m)>=t->deadline) { ndis_mp_fault(m,"ndis-protocol-send-timeout");return; }
    }
    /* Resubmit in arrival order once the miniport has room again. */
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS && live(m) && !m->tx_blocked && m->state==NDIS_MP_RUNNING &&
        !m->power_phase;i++)
        if(m->ptx[i].live && !m->ptx[i].submitted) ptx_submit(m,i);
}
uint32_t ndis_mp_protocol_send(struct ndis_miniport *m,uint32_t packet)
{
    if(!live(m) || !packet) return NDIS_FAILURE;
    if(m->state!=NDIS_MP_RUNNING && m->state!=NDIS_MP_RESETTING && m->state!=NDIS_MP_CONFIGURING) return NDIS_BIND_ADAPTER_NOT_READY;
    unsigned i=0;
    while(i<NDIS_MP_PROTOCOL_SENDS && m->ptx[i].live) i++;
    if(i==NDIS_MP_PROTOCOL_SENDS) return NDIS_RESOURCES;
    struct ndis_mp_ptx *t=&m->ptx[i];
    if(!t->array && !(t->array=alloc(m,4))) return NDIS_RESOURCES;
    uint32_t array=t->array;
    *t=(struct ndis_mp_ptx){.packet=packet,.array=array,.live=true};
    /* Sent at once when the miniport can take it; otherwise queued (a reset
     * in progress, RESOURCES back-pressure, a power transition) as NDIS
     * queues sends for the adapter. */
    if(m->state==NDIS_MP_RUNNING && !m->tx_blocked && !m->power_phase) ptx_submit(m,i);
    return live(m)?NDIS_PENDING:NDIS_FAILURE;
}
static void preq_poll(struct ndis_miniport *m)
{
    if(!m->preq.live || m->control.live || m->state!=NDIS_MP_RUNNING || m->power_phase || m->lifecycle) return;
    uint32_t va=m->preq.buffer;
    /* OID_GEN_CURRENT_PACKET_FILTER is the union of every binding's filter
     * (NDIS's filter library): while this miniport also feeds the netif,
     * its directed+broadcast filter stays in. */
    if(m->preq.set && m->preq.oid==0x0001010eu && m->preq.bytes==4 && m->netif) {
        uint32_t filter;
        if(!rd(m,m->preq.buffer,&filter,4)) return;
        filter|=m->filter;va=m->control_buffer;
        if(!wr(m,va,&filter,4)) return;
    }
    m->preq.live=false;
    if(!oid_submit(m,m->preq.set,m->preq.oid,va,m->preq.bytes,true)) {
        if(live(m) && published(m)) (void)ndis_bind_request_complete(m->engine,(unsigned)m->engine_adapter,NDIS_FAILURE,0,0);
    }
}
uint32_t ndis_mp_protocol_request(struct ndis_miniport *m,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes)
{
    if(!live(m) || m->preq.live || m->control_protocol) return NDIS_FAILURE;
    if(m->state==NDIS_MP_HALTING || m->state==NDIS_MP_STOPPED || m->state==NDIS_MP_SHUTTING) return NDIS_BIND_ADAPTER_NOT_READY;
    if(bytes && !buffer) return NDIS_INVALID_LENGTH;
    m->preq.oid=oid;m->preq.buffer=buffer;m->preq.bytes=bytes;m->preq.set=set;m->preq.live=true;
    preq_poll(m);
    return live(m)?NDIS_PENDING:NDIS_FAILURE;
}
static void reset_try(struct ndis_miniport *m)
{
    if(!m->reset_wanted || m->state!=NDIS_MP_RUNNING || m->control.live || m->lifecycle || m->power_phase) return;
    if(ndis_mp_reset(m)) m->reset_wanted=false;
    else if(live(m)) ndis_mp_fault(m,"ndis-protocol-reset-queue");
}
uint32_t ndis_mp_protocol_reset(struct ndis_miniport *m)
{
    if(!live(m)) return NDIS_FAILURE;
    if(m->state==NDIS_MP_RESETTING || m->reset_wanted || m->reset_protocol) return NDIS_BIND_RESET_IN_PROGRESS;
    if(m->state!=NDIS_MP_RUNNING && m->state!=NDIS_MP_CONFIGURING) return NDIS_BIND_ADAPTER_NOT_READY;
    m->reset_wanted=m->reset_protocol=true;
    reset_try(m);
    return live(m)?NDIS_PENDING:NDIS_FAILURE;
}
static void return_poll(struct ndis_miniport *m)
{
    for(unsigned h=0;h<NDIS_MP_HELD && live(m);h++) {
        if(!m->held[h].live || !m->held[h].returned) continue;
        unsigned j=0;while(j<NDIS_RING_SLOTS && m->returns[j].live) j++;
        if(j==NDIS_RING_SLOTS) return;                 /* the next poll, once a return finished */
        uint32_t a[2]={m->context,m->held[h].packet};
        m->returns[j].packet=a[1];m->returns[j].live=true;m->held[h].live=false;
        if(!enqueue(m,NDIS_HOST_DPC,m->chars.return_packet,2,a,&m->returns[j].token)) {
            m->returns[j].live=false;ndis_mp_fault(m,"ndis-protocol-return-queue");return;
        }
    }
}
void ndis_mp_protocol_returned(struct ndis_miniport *m,uint32_t packet)
{
    /* A packet indicated as RESOURCES (copy) is the miniport's already;
     * a held one goes back through MiniportReturnPacket at DISPATCH_LEVEL. */
    if(!live(m)) return;
    for(unsigned h=0;h<NDIS_MP_HELD;h++) if(m->held[h].live && !m->held[h].returned && m->held[h].packet==packet) {
        m->held[h].returned=true;return_poll(m);return;
    }
}
bool ndis_mp_protocol_idle(const struct ndis_miniport *m)
{
    if(!m) return true;
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS;i++) if(m->ptx[i].live) return false;
    for(unsigned i=0;i<NDIS_MP_HELD;i++) if(m->held[i].live) return false;
    return !m->preq.live && !m->control_protocol && !m->reset_wanted && !m->reset_protocol;
}
int ndis_mp_layered(struct ndis_miniport *m,uint32_t address,uint32_t bytes)
{
    /* The engine validated the table at NdisIMRegisterLayeredMiniport and
     * keeps the host copy (4.0: 72 bytes, 5.0: 96, 5.1: 124). */
    if(!live(m) || m->state!=NDIS_MP_NEW || (bytes!=72 && bytes!=96 && bytes!=124)) return 0;
    struct ndis_chars32 c={0};
    if(!rd(m,address,&c,bytes)) return 0;
    unsigned expected=c.major==4 && !c.minor?72u:c.major==5 && !c.minor?96u:c.major==5 && c.minor==1?124u:0;
    if(expected!=bytes || !c.initialize || !c.halt || !c.query || !c.set || !c.reset || (!c.send && !c.send_packets)) return 0;
    m->chars=c;m->virtual_adapter=true;m->netif=false;
    /* A failed MiniportInitialize is the instance's problem (the engine
     * marks it failed), not a host fault, as a child below a bus. */
    m->hold_initialize=true;m->entry_done=true;m->state=NDIS_MP_REGISTERED;
    record(m,"layered-registered");
    return ndis_mp_initialize(m);
}
int ndis_mp_adapter(struct ndis_miniport *m,const struct ndis_miniport *driver)
{
    /* Round 32 (agent H): a first adapter halted alone by a Disable keeps
     * the driver's registration (NdisMRegisterMiniport is per driver). */
    const bool halted_alone=driver && driver->state==NDIS_MP_STOPPED && driver->admin_halted && driver->entry_done;
    if(!live(m) || m->state!=NDIS_MP_NEW || !driver || driver==m || driver->nt!=m->nt || driver->virtual_adapter ||
       driver->team_member || !driver->chars.initialize || !driver->driver_object ||
       (driver->state!=NDIS_MP_RUNNING && driver->state!=NDIS_MP_INITIALIZING && driver->state!=NDIS_MP_REGISTERED &&
        driver->state!=NDIS_MP_RESETTING && driver->state!=NDIS_MP_CONFIGURING && !halted_alone)) return 0;
    m->chars=driver->chars;m->driver_object=driver->driver_object;m->team_member=true;m->netif=false;
    m->hold_initialize=true;m->entry_done=true;m->state=NDIS_MP_REGISTERED;
    record(m,"adapter-registered");
    return ndis_mp_initialize(m);
}
int ndis_mp_readapt(struct ndis_miniport *m)
{
    if(!live(m) || m->state!=NDIS_MP_STOPPED || !m->halted || !m->admin_halted || m->team_member || m->virtual_adapter ||
       !m->entry_done || m->lifecycle || m->control.live) return 0;
    struct ndis_nt_runtime *nt=m->nt;struct ndis_channel *channel=m->channel;const struct ndis_mp_ops ops=m->ops;
    const struct ndis_chars32 chars=m->chars;
    const uint32_t generation=m->generation,wrapper=m->wrapper,adapter=m->adapter,config=m->config,scratch=m->scratch,
                   control=m->control_buffer,driver=m->driver_object,unload=m->unload;
    const unsigned raw_irq=m->raw_irq;struct ndis_binding *engine=m->engine;const bool netif=m->netif;
    const uint32_t medium=m->medium,interface_type=m->interface_type;
    const bool isa_interrupt=m->isa_interrupt,isa_latched=m->isa_latched;
    /* The channel's cursors (the netif's frames continue where they are)
     * and the protocol-send arrays already in host pool are not the
     * adapter's instance state. */
    const uint32_t tx_consumed=m->tx_consumed,rx_published=m->rx_published;
    uint32_t credit[NDIS_RING_SLOTS],arrays[NDIS_MP_PROTOCOL_SENDS];
    memcpy(credit,m->rx_credit,sizeof(credit));
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS;i++) arrays[i]=m->ptx[i].array;
    /* Map registers its MiniportHalt did not free go with the halted instance. */
    if(!ndis_nt_dma_release_for(nt,adapter)) { ndis_mp_fault(m,"ndis-readapt-map-registers");return 0; }
    memset(m,0,sizeof(*m));
    m->tx_consumed=tx_consumed;m->rx_published=rx_published;memcpy(m->rx_credit,credit,sizeof(credit));
    for(unsigned i=0;i<NDIS_MP_PROTOCOL_SENDS;i++) m->ptx[i].array=arrays[i];
    m->nt=nt;m->channel=channel;m->ops=ops;m->chars=chars;m->generation=generation;m->wrapper=wrapper;m->adapter=adapter;
    m->config=config;m->scratch=scratch;m->control_buffer=control;m->driver_object=driver;m->unload=unload;m->raw_irq=raw_irq;
    m->engine=engine;m->engine_adapter=-1;m->netif=netif;m->serialized=true;
    m->medium=medium;m->interface_type=interface_type;m->isa_interrupt=isa_interrupt;m->isa_latched=isa_latched;
    m->irda_tx_bofs=48;m->irda_tx_turnaround=10000;
    m->hold_initialize=true;m->entry_done=true;m->state=NDIS_MP_REGISTERED;
    struct ndis_block32 block={0};block.filter[0]=adapter;block.medium=medium;
    if(!wr(m,adapter,&block,sizeof(block))) { ndis_mp_fault(m,"ndis-readapt-block");return 0; }
    record(m,"adapter-restarting");
    return ndis_mp_initialize(m);
}
int ndis_mp_netif_handover(struct ndis_miniport *from,struct ndis_miniport *to)
{
    if(!from || !to || from==to || !from->netif || to->netif || from->channel!=to->channel) return 0;
    from->netif_yield=true;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(from->tx[i].live) return 0;   /* drains first */
    to->tx_consumed=from->tx_consumed;to->rx_published=from->rx_published;
    memcpy(to->rx_credit,from->rx_credit,sizeof(to->rx_credit));
    from->netif=false;from->netif_yield=false;to->netif=true;to->netif_yield=false;
    to->ops.link(to->ops.context,to->carrier && to->state==NDIS_MP_RUNNING);
    record(to,"netif-attached");
    return 1;
}
