/* fx-ndis round 32 (agent G): the NDIS system-DMA services and the NDIS 4.0
 * intermediate-driver context switch through ndis_service (smcirda.sys's
 * imports), included by miniport_test.c. The controller is a model (its
 * programming is sysdma_test.c's); here: the NDIS handles, the copies
 * through the map buffer, the statuses, the error log of a conflict, and
 * NdisIMSwitchToMiniport / NdisIMRevertBack / NdisIMQueueMiniportCallback. */
#include "src/kernel/ndis/sysdma.h"
static uint8_t r32d_count[2];static unsigned r32d_reads,r32d_logged;static uint32_t r32d_log_code,r32d_log_value;
static bool r32d_conflict;
static void r32d_out(void *c,uint16_t port,uint8_t v) { (void)c;(void)port;(void)v; }
static uint8_t r32d_in(void *c,uint16_t port) { (void)c;(void)port;return r32d_count[r32d_reads++&1u]; }
static uint32_t r32d_exclude(void *c) { (void)c;return 0; }
static void r32d_restore(void *c,uint32_t f) { (void)c;(void)f; }
static int r32d_claim(void *c,unsigned ch,int *h,uint32_t *g) { (void)c;if(r32d_conflict) return -16;*h=(int)ch;*g=1;return 0; }
static void r32d_release(void *c,unsigned ch,int h,uint32_t g,bool q) { (void)c;(void)ch;(void)h;(void)g;(void)q; }
static void *r32d_buffer(void *c,uint32_t bytes,uint32_t *physical) { (void)c;*physical=0x200000u;return aligned_alloc(4096,bytes); }
static void r32d_free(void *c,void *p,uint32_t bytes,uint32_t physical,bool q) { (void)c;(void)bytes;(void)physical;(void)q;free(p); }
static void r32d_log(void *ctx,uint32_t code,const uint32_t *data,unsigned n)
{ (void)ctx;r32d_logged++;r32d_log_code=code;r32d_log_value=n?data[0]:0; }
static uint32_t r32d_word(uint32_t at) { uint32_t v=0;assert(rd(0,at,&v,4));return v; }
static void round32_system_dma(void)
{
    mp_setup(false);
    static struct ndis_sysdma model;memset(&model,0,sizeof(model));
    model.ops=(struct ndis_sysdma_ops){0,r32d_out,r32d_in,r32d_exclude,r32d_restore,r32d_claim,r32d_release,r32d_buffer,r32d_free};
    uint32_t out=ndis_nt_pool(&r,0,64,1),desc=ndis_nt_pool(&r,0,20,1),handle=0;
    struct ndis_sysdma_description q={.channel=3};assert(wr(0,desc,&q,sizeof(q)));
    /* No system DMA in this host: as HalGetAdapter without an adapter. */
    uint32_t reg[6]={out,mp.adapter,0,0,desc,1600};
    assert(svc(NDIS_OP_NdisMRegisterDmaChannel,reg,6)==NDIS_RESOURCES && !r32d_word(out));
    ns.sysdma=&model;
    assert(svc(NDIS_OP_NdisMRegisterDmaChannel,reg,6)==NDIS_SUCCESS && (handle=r32d_word(out)) && model.channel[0].live &&
           model.channel[0].handle==handle && model.channel[0].bytes==4096 && r32d_word(handle)==0x616d444eu);
    /* A claim another device holds: NDIS_STATUS_RESOURCE_CONFLICT, logged. */
    ns.ops.log=r32d_log;r32d_conflict=true;q.channel=1;assert(wr(0,desc,&q,sizeof(q)));
    assert(svc(NDIS_OP_NdisMRegisterDmaChannel,reg,6)==0xc001001eu && r32d_logged==1 && r32d_log_code==0xc000138cu && r32d_log_value==1);
    r32d_conflict=false;ns.ops.log=fake_log;
    /* Outbound: the buffer's bytes [4, 36) into the map buffer before the controller runs. */
    uint8_t pattern[64];for(unsigned i=0;i<64;i++) pattern[i]=(uint8_t)(i*7+1);
    uint32_t data=ndis_nt_pool(&r,0,64,1),mdl=ndis_nt_mdl(&r,data,64),st=out+8;assert(wr(0,data,pattern,64));
    uint32_t xfer[6]={st,handle,mdl,4,32,1};
    assert(!svc(NDIS_OP_NdisSetupDmaTransfer,xfer,6) && r32d_word(st)==NDIS_SUCCESS && model.channel[0].busy &&
           !memcmp(model.channel[0].buffer,pattern+4,32));
    assert(!svc(NDIS_OP_NdisSetupDmaTransfer,xfer,6) && r32d_word(st)==NDIS_RESOURCES);                 /* channel busy */
    r32d_count[0]=0x0f;r32d_count[1]=0;assert(svc(NDIS_OP_NdisMReadDmaCounter,&handle,1)==16);           /* bytes remaining */
    assert(!svc(NDIS_OP_NdisCompleteDmaTransfer,xfer,6) && r32d_word(st)==NDIS_SUCCESS && !model.channel[0].busy);
    /* Inbound: the map buffer's bytes back into [4, 36) at completion only. */
    xfer[5]=0;assert(!svc(NDIS_OP_NdisSetupDmaTransfer,xfer,6) && r32d_word(st)==NDIS_SUCCESS);
    memset(model.channel[0].buffer,0x5a,32);
    uint8_t back[64];assert(rd(0,data,back,64) && !memcmp(back,pattern,64));
    assert(!svc(NDIS_OP_NdisCompleteDmaTransfer,xfer,6) && r32d_word(st)==NDIS_SUCCESS);
    assert(rd(0,data,back,64) && !memcmp(back,pattern,4) && back[4]==0x5a && back[35]==0x5a && !memcmp(back+36,pattern+36,28));
    /* A range outside the buffer, a length over the map buffer: RESOURCES; a
     * completion that matches no setup: RESOURCES (released, incoherent). */
    xfer[3]=40;assert(!svc(NDIS_OP_NdisSetupDmaTransfer,xfer,6) && r32d_word(st)==NDIS_RESOURCES);
    xfer[3]=0;assert(!svc(NDIS_OP_NdisCompleteDmaTransfer,xfer,6) && r32d_word(st)==NDIS_RESOURCES);
    assert(!svc(NDIS_OP_NdisMDeregisterDmaChannel,&handle,1) && !model.channel[0].live && h.state==NDIS_HOST_LIVE);
    /* A handle that is not a DMA channel's: a contained fault. */
    assert(svc(NDIS_OP_NdisMReadDmaCounter,&handle,1)==NDIS_FAILURE && h.state==NDIS_HOST_QUARANTINED);
    ns.sysdma=0;
    /* NdisIMSwitchToMiniport: TRUE at DISPATCH_LEVEL until NdisIMRevertBack;
     * FALSE while a switch is in effect. */
    mp_setup(false);
    uint32_t sw=ndis_nt_pool(&r,0,8,1),sa[2]={mp.adapter,sw};
    assert(svc(NDIS_OP_NdisIMSwitchToMiniport,sa,2)==1 && h.irql==2);
    const uint32_t switched=r32d_word(sw);assert(switched);
    assert(svc(NDIS_OP_NdisIMSwitchToMiniport,sa,2)==0 && !r32d_word(sw) && h.irql==2);
    uint32_t rb[2]={mp.adapter,switched};assert(!svc(NDIS_OP_NdisIMRevertBack,rb,2) && !h.irql);
    /* NdisIMQueueMiniportCallback: MiniportCallback(MiniportAdapterContext,
     * CallbackContext) queued at DISPATCH_LEVEL, NDIS_STATUS_PENDING. */
    uint32_t qc[3]={mp.adapter,0x100000+HANG,0x4242};
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_PENDING);
    bool queued=false;
    for(unsigned i=0;i<64;i++) if(calls[i].live && calls[i].kind==NDIS_HOST_DPC && calls[i].fn==0x100000+HANG &&
        calls[i].args[0]==mp.context && calls[i].args[1]==0x4242) queued=true;
    assert(queued && h.state==NDIS_HOST_LIVE);
    qc[1]=0x7000;assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_FAILURE && h.state==NDIS_HOST_LIVE);  /* not its code */
    /* NdisIMRevertBack without the preceding switch's handle: a fatal error, contained. */
    assert(svc(NDIS_OP_NdisIMRevertBack,rb,2)==NDIS_FAILURE && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NDIS round 32 system DMA and IM context switch: register (resources, conflict logged), setup/complete "
         "through the map buffer, counter, deregister; NdisIMSwitchToMiniport/RevertBack, NdisIMQueueMiniportCallback");
}
