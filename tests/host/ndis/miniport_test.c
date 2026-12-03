/* Reuse the synthetic resident-memory/ledger backend, not vendor code. */
#define main nt_fixture_main
#include "nt_runtime_test.c"
#include "ndp_views.h"
#undef main
#include "src/kernel/ndis/ndis_services.h"
#include "sdk/private/ndis_names.h"
#include <stddef.h>
#include "src/kernel/ndis/activation.h"
#include "src/kernel/ndis/bus.h"
#include "src/kernel/ndis/upper.h"   /* round 31: a virtual instance in round31_services */
#include <ciuki/abi.h>
static struct ndis_activation *admission;
static bool defer_start,fail_initialize,attempt_marker;
#include "tests/host/ndis/census_imports.h"
static struct ndis_miniport mp;
static struct ndis_services ns;
/* fx-ndis round 15: the cases edit a v1-v7 style in-place configuration;
 * config_sync gives the services its v9 record (values in the tail) before
 * each service call. */
static struct ndp_manifest_v7 configuration;
static struct ndp_manifest *config_record;
#define CONFIG ((const struct ndp_manifest *)(const void *)&configuration)
static struct ndis_channel channel;
static struct ndis_channel_shared shared;
static struct { uint32_t token,fn,args[7],value;bool ready,live; } cq[32];   /* round 30: ProtocolReceive takes 7 */
static struct ndis_chars32 chars;
static unsigned chars_bytes=sizeof(struct ndis_chars32);
static unsigned completed,returned,records,irqs,transferred;
static uint32_t last_isr;
static bool deserialize,pending_oid,reset_async,inline_complete,carrier;
static bool r34_irda_model,r34_irda_bad_speeds,r34_irda_bad_medium;
static uint32_t send_status,rx_packet;
static unsigned device_refusals;
static char refused_driver[32];
static void mp_refuse(void *ctx,const char *driver) { (void)ctx;device_refusals++;snprintf(refused_driver,sizeof(refused_driver),"%s",driver); }
enum { ENTRY=0,INIT=16,HALT=32,QUERY=48,SET=64,RESET=80,SEND=96,RETURN=112,HANG=128,TRANSFER=144,ISR=160,DPC=176,PNP=192,SHUTDOWN=208,SYNC=224,ALLOCATE=240 };
/* Round 20: MiniportAllocateComplete's arguments and the IRQL it ran at. */
static uint32_t allocated[5],allocated_physical;static unsigned allocate_calls;static uint8_t allocate_irql;
static void config_sync(void)
{
    if(!ns.parameters || (ns.parameters!=CONFIG && ns.parameters!=config_record)) return;
    unsigned n=configuration.parameter_count<NDP_PARAMS?configuration.parameter_count:NDP_PARAMS;size_t pool=0;
    for(unsigned i=0;i<n;i++) pool+=ndp_pad4(ndp_parameter_at(&configuration,i)->bytes);
    size_t total=sizeof(struct ndp_manifest)+n*sizeof(struct ndp_value)+pool;
    free(config_record);config_record=calloc(1,total);assert(config_record);
    config_record->version=NDP_VERSION;config_record->size=(uint32_t)total;config_record->parameter_count=n;
    config_record->tail.value_pool=(uint32_t)pool;
    memcpy(config_record->service,configuration.service,sizeof(config_record->service)); /* round 20: the service key's name */
    struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(config_record);uint8_t *data=(uint8_t *)(values+n);uint32_t at=0;
    for(unsigned i=0;i<n;i++) {
        const struct ndp_parameter *p=ndp_parameter_at(&configuration,i);
        memcpy(values[i].key,p->key,128);memcpy(values[i].name,p->name,64);values[i].type=p->type;values[i].bytes=p->bytes;
        values[i].offset=at;memcpy(data+at,p->data,p->bytes);at+=ndp_pad4(p->bytes);
    }
    ns.parameters=config_record;
}
static uint32_t svc(unsigned op,const uint32_t *a,unsigned count)
{ config_sync();memcpy(memory+0xe000,a,count*4);return ndis_service(&ns,op,0x20e000); }
static int mp_queue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    (void)ctx;assert(argc<=7);unsigned i=0;while(i<32 && cq[i].live) i++;assert(i<32);
    if(!ndis_host_enqueue(&h,kind,fn,0,now/10,token)) return 0;
    cq[i].token=*token;cq[i].fn=fn;if(argc) memcpy(cq[i].args,args,argc*4);cq[i].ready=false;cq[i].live=true;return 1;
}
static int mp_result(void *ctx,uint32_t token,uint32_t *value)
{
    (void)ctx;
    for(unsigned i=0;i<32;i++) if(cq[i].live && cq[i].ready && cq[i].token==token) {
        *value=cq[i].value;cq[i].live=false;return 1;
    }
    return 0;
}
static int mp_irq(void *ctx,bool install,uint32_t isr,uint32_t dpc)
{ (void)ctx;if(install) { assert((!isr || isr==0x100000+ISR) && dpc==0x100000+DPC);last_isr=isr;irqs++; }else irqs--;return 1; }
static void mp_link(void *ctx,bool on) { (void)ctx;carrier=on; }
static void mp_record(void *ctx,const char *phase) { (void)ctx;assert(phase);records++; }
static void done(void *ctx,uint32_t token,int status) { (void)ctx;assert(token);assert(status==0 || status==-1);completed++;if(admission) ndis_activation_packet(admission,true,status==0); }
static unsigned fake_pci(void *ctx,bool write,unsigned off,void *data,unsigned n)
{ (void)ctx;(void)write;(void)off;memset(data,0,n);return n; }
static uint32_t fake_port(void *ctx,unsigned base,unsigned bytes,bool release)
{ (void)ctx;(void)release;return base==0x3000 && bytes==32?base:0; }
static uint32_t fake_mmio(void *ctx,uint32_t address,unsigned bytes,bool release)
{ (void)ctx;(void)address;(void)bytes;(void)release;return 0; }
static unsigned fake_resources(void *ctx,void *data,unsigned n)
{ (void)ctx;assert(n>=8);memset(data,0,8);return 8; }
static void fake_log(void *ctx,uint32_t code,const uint32_t *data,unsigned n)
{ (void)ctx;(void)code;(void)data;(void)n; }
/* NdisOpenFile source fixture: name -> contents; "flaky" changes size. */
static unsigned file_reads;
static int fake_file(void *ctx,const char *name,uint32_t offset,void *out,uint32_t bytes,uint32_t *size)
{
    (void)ctx;static uint8_t big[40000];static const char asf[]="ASF!\x2a\0\0\0table";
    const uint8_t *data=0;uint32_t length=0;file_reads++;
    if(!strcmp(name,"AcpiAsf.bin")) { data=(const uint8_t *)asf;length=sizeof(asf); }
    else if(!strcmp(name,"sub\\fw.bin")) { data=(const uint8_t *)"fw";length=2; }
    else if(!strcmp(name,"empty.bin")) { data=big;length=0; }
    else if(!strcmp(name,"big.bin")) { data=big;length=sizeof(big); }
    else if(!strcmp(name,"flaky.bin")) { data=big;length=file_reads>1?600:300; }
    else if(!strcmp(name,"broken.bin")) return -EIO;
    else return -ENOENT;
    *size=length;
    if(bytes) { assert(offset<=length && bytes<=length-offset);memcpy(out,data+offset,bytes); }
    return 0;
}
/* fx-ndis round 32 (teams): a second adapter of the model driver (its
 * MiniportInitialize, OIDs and sends answered for its own block) and the
 * team IM model (r32_team.inc). */
static struct ndis_upper r30u;
static struct ndis_miniport *r32_member_mp;static uint32_t r32_member_context;
static bool r32_team_execute(uint32_t fn,uint32_t *a,uint32_t *result);
static bool r33c_execute(uint32_t fn,uint32_t *a,uint32_t *result);   /* round 33 (agent C): a second miniport driver */
static struct ndis_miniport *r32_by_context(uint32_t context)
{ return r32_member_mp && context && context==r32_member_context?r32_member_mp:&mp; }
static uint32_t query_oid(const uint32_t *a)
{
    uint32_t value=0,bytes=4;uint8_t data[256]={0};
    static const uint32_t supported[]={0x10101,0x10102,0x10103,0x10104,0x10105,0x10106,0x10107,0x10111,
        0x10113,0x10114,0x10115,0x1010e,0x1010f,0x1010c,0x1010d,0x10110,0x01010101,0x01010102,0x01010103,0x01010104};
    if(r34_irda_model) {
        static const uint32_t irda[]={0x10101,0x10102,0x10103,0x10104,OID_IRDA_TURNAROUND_TIME,OID_IRDA_SUPPORTED_SPEEDS,
            OID_IRDA_LINK_SPEED,OID_IRDA_MEDIA_BUSY,OID_IRDA_EXTRA_RCV_BOFS};
        switch(a[1]) {
        case 0x10101:bytes=sizeof(irda);memcpy(data,irda,bytes);break;
        case 0x10102:case 0x10103:value=r34_irda_bad_medium?0:10;break;
        case 0x10104:break;
        case OID_IRDA_TURNAROUND_TIME:value=1000;break;
        case OID_IRDA_SUPPORTED_SPEEDS: {
            uint32_t speeds[]={r34_irda_bad_speeds?19200:9600,115200,4000000};bytes=sizeof(speeds);memcpy(data,speeds,bytes);break;
        }
        case OID_IRDA_EXTRA_RCV_BOFS:value=12;break;
        default:assert(!"Ethernet OID on IrDA");
        }
        if(bytes==4) memcpy(data,&value,4);
        assert(bytes<=a[3] && wr(0,a[2],data,bytes) && wr(0,a[4],&bytes,4));return NDIS_SUCCESS;
    }
    switch(a[1]) {
    case 0x10101:bytes=sizeof(supported);memcpy(data,supported,bytes);break;
    case 0x10105:case 0x10106:value=1500;break;
    case 0x10111:value=1514;break;
    case 0x10107:value=1000000;break;
    case 0x01010104:value=32;break;
    case 0x10115:value=16;break;
    case 0x1010c:value=0x8086;break;
    case 0x1010d:bytes=5;memcpy(data,"test",5);break;
    case 0x10110:bytes=2;data[1]=5;break;
    case 0x01010101:case 0x01010102:bytes=6;data[0]=2;data[5]=r32_by_context(a[0])==&mp?7:8;break;   /* round 32: its own MAC */
    default:break;
    }
    if(bytes==4) memcpy(data,&value,4);
    assert(bytes<=a[3] && wr(0,a[2],data,bytes) && wr(0,a[4],&bytes,4));
    if(pending_oid) { assert(ndis_mp_oid_complete(r32_by_context(a[0]),false,NDIS_SUCCESS));return NDIS_PENDING; }
    return NDIS_SUCCESS;
}
/* fx-ndis round 30: the model IM driver's protocol and layered-miniport
 * handlers (r30_execute, defined with its test below). */
static bool r30_execute(uint32_t fn,uint32_t *a,uint32_t *result);
static bool run_callback(void)
{
    struct ndis_host_event e;if(!ndis_host_take(&h,now/10,&e)) return false;
    unsigned i=0;while(i<32 && (!cq[i].live || cq[i].token!=e.token)) i++;assert(i<32);
    uint32_t *a=cq[i].args,result=0;
    switch(cq[i].fn-0x100000) {
    case ENTRY: {
        uint32_t ca=ndis_nt_pool(&r,0,sizeof(chars),1);assert(ca && wr(0,ca,&chars,sizeof(chars)));
        uint32_t v[4]={mp.scratch+64,0x20d000,0x20d100,0};assert(!svc(NDIS_OP_NdisInitializeWrapper,v,4));
        uint32_t reg[3]={mp.wrapper,ca,chars_bytes};assert(!svc(NDIS_OP_NdisMRegisterMiniport,reg,3));break;
    }
    case INIT: {
        if(fail_initialize) { result=NDIS_FAILURE;break; }
        /* Round 32 (teams): a member's MiniportInitialize names its own block. */
        struct ndis_miniport *im=a[4]==mp.adapter?&mp:ndis_upper_member_by_adapter(&r30u,a[4]);
        uint32_t medium;assert(im && a[3]==1 && a[4]==im->adapter && rd(0,a[2],&medium,4) && medium==(r34_irda_model?10u:0u));
        uint32_t selected=0;assert(wr(0,a[1],&selected,4));
        uint32_t context=ndis_nt_pool(&r,0,64,1);
        if(im!=&mp) { r32_member_mp=im;r32_member_context=context; }
        if(mp.chars.major==3) {
            uint32_t v[4]={im->adapter,context,0xaabbcc01,5}; /* BOOLEAN is the low byte */
            assert(!svc(NDIS_OP_NdisMSetAttributes,v,4) && im->hang_seconds==2 && im->serialized);
        } else {
            uint32_t v[5]={im->adapter,context,3,(r34_irda_model?0u:NDIS_BUS_MASTER)|(deserialize?NDIS_DESERIALIZE:0),r34_irda_model?14u:5u};
            assert(!svc(NDIS_OP_NdisMSetAttributesEx,v,5) && im->hang_seconds==2);
        }
        /* A miniport that treats its optional control device as optional continues initialization. */
        uint32_t dev[6]={mp.wrapper,0x20d000,0x20d100,0x20d200,0x20d300,0x20d400},unchanged=0xa5a5a5a5;
        assert(wr(0,0x20d400,&unchanged,4));
        assert(svc(NDIS_OP_NdisMRegisterDevice,dev,6)==NDIS_NOT_SUPPORTED && mp.state!=NDIS_MP_FAILED);
        assert(rd(0,0x20d400,&unchanged,4) && unchanged==0xa5a5a5a5); /* no handle was produced */
        uint32_t irq[7]={context,im->adapter,im->raw_irq,im->raw_irq,1,r34_irda_model?0u:1u,r34_irda_model?1u:0u};assert(!svc(NDIS_OP_NdisMRegisterInterrupt,irq,7));break;
    }
    case QUERY:result=query_oid(a);break;
    case SET:assert(wr(0,a[4],a+3,4));break;
    case SEND: {
        uint32_t packet=a[1];
        if(mp.chars.send_packets) {
            assert(a[2]==1 && rd(0,a[1],&packet,4));
            assert(wr(0,packet+100,&send_status,4));
        } else { assert(a[2]==0);result=send_status; }
        if(inline_complete) assert(ndis_mp_send_complete(r32_by_context(a[0]),packet,NDIS_SUCCESS));break;
    }
    case RETURN:assert(a[1]==rx_packet);returned++;break;
    case RESET:if(reset_async) result=NDIS_PENDING;else { uint32_t one=1;assert(wr(0,a[0],&one,4)); }break;
    case HALT:break;
    case TRANSFER: {
        struct ndis_packet32 p;struct ndis_nt_mdl32 b;
        assert(rd(0,a[0],&p,56) && rd(0,p.head,&b,sizeof(b)));
        uint8_t frame[64]={0};assert(a[5]<=sizeof(frame));memset(frame,0x5a,a[5]);
        assert(wr(0,b.mapped,frame,a[5]) && wr(0,a[1],a+5,4));transferred++;break;
    }
    case SYNC:assert(h.synchronized && h.irql==5);result=1;break;
    case ALLOCATE: {
        memcpy(allocated,a,20);allocate_calls++;allocate_irql=h.irql;
        uint32_t pa[2];assert(rd(0,a[2],pa,8) && !pa[1]);allocated_physical=pa[0];break;
    }
    case HANG:case PNP:case SHUTDOWN:case ISR:case DPC:break;
    default:assert(r30_execute(cq[i].fn,a,&result) || r32_team_execute(cq[i].fn,a,&result) || r33c_execute(cq[i].fn,a,&result));
    }
    assert(ndis_host_complete(&h,7,e.token,now/10));cq[i].value=result;cq[i].ready=true;return true;
}
static void tick(void) { ndis_mp_poll(&mp);(void)run_callback();ndis_mp_poll(&mp); }
static void until_running(void)
{ for(unsigned i=0;i<200 && mp.state!=NDIS_MP_RUNNING;i++) tick();assert(mp.state==NDIS_MP_RUNNING && carrier); }
static void mp_setup(bool deserialized)
{
    chars_bytes=sizeof(struct ndis_chars32);
    setup();h.depth=h.count=0;h.irql=0;
    memset(cq,0,sizeof(cq));memset(&ns,0,sizeof(ns));completed=returned=records=irqs=transferred=0;
    deserialize=deserialized;pending_oid=true;reset_async=inline_complete=false;send_status=NDIS_PENDING;
    struct ndis_mp_ops ops={0,mp_queue,mp_result,mp_irq,mp_link,mp_record};
    struct ndis_service_ops so={0,fake_pci,fake_port,fake_mmio,fake_resources,fake_log,mp_refuse,fake_file,0,0,0,0,0,0,0,0,0};   /* round 31: no control-device services by default */
    assert(ndis_channel_init(&channel,&shared,7,0,simple,simple,done));
    assert(ndis_mp_init(&mp,&r,&channel,&ops));mp.raw_irq=11;
    assert(ndis_services_init(&ns,&mp,&so,0x500000));
    chars=(struct ndis_chars32){.major=5,.minor=1,.initialize=0x100000+INIT,.halt=0x100000+HALT,
        .query=0x100000+QUERY,.set=0x100000+SET,.reset=0x100000+RESET,.send_packets=0x100000+SEND,
        .return_packet=0x100000+RETURN,.transfer=0x100000+TRANSFER,.isr=0x100000+ISR,.handle_irq=0x100000+DPC,
        .pnp=0x100000+PNP,.shutdown=0x100000+SHUTDOWN};
    if(defer_start) return;
    assert(ndis_mp_start(&mp,0x20d000,0x20d100));until_running();assert(irqs==1 && records>=4);
    struct ndis_block32 block;assert(rd(0,mp.adapter,&block,sizeof(block)));
    assert(block.send_complete==0x500000+NDIS_OP_NdisMSendComplete*32 && block.adapter_context==mp.context);
}
static void rx(void)
{
    uint32_t data=ndis_nt_pool(&r,0,60,1),mdl=ndis_nt_mdl(&r,data,60);
    uint8_t frame[60]={2};frame[12]=8;assert(wr(0,data,frame,60));
    rx_packet=ndis_mp_packet_alloc(&mp,0,16);
    struct ndis_packet32 p={.head=mdl,.tail=mdl,.oob=72,.packet_flags=0xc0,.status=NDIS_SUCCESS};
    assert(wr(0,rx_packet,&p,sizeof(p)) && ndis_mp_receive(&mp,&rx_packet,1));
    uint8_t out[NDIS_RING_FRAME];unsigned length;
    assert(ndis_channel_receive(&channel,out,&length)==1 && length==60 && !memcmp(out,frame,60));
    if(admission) ndis_activation_packet(admission,false,true);
    if(deserialize) { assert(!ndis_mp_receive(&mp,&rx_packet,1));tick();assert(returned==1); }
    else assert(returned==0);
    uint32_t resources=NDIS_RESOURCES;assert(wr(0,rx_packet+100,&resources,4));
    assert(ndis_mp_receive(&mp,&rx_packet,1));tick();assert(returned==(unsigned)deserialize);
    struct ndis_nt_mdl32 b;assert(rd(0,mdl,&b,sizeof(b)));b.next=mdl;assert(wr(0,mdl,&b,sizeof(b)));
    assert(!ndis_mp_receive(&mp,&rx_packet,1)); /* cycle refused before any copy */
}
static void census_resolution(void)
{
    size_t total;const struct ndis_export *table=ndis_exports(&total);
    const char *const (*sets[3])[2]={census_e1000325,census_atnicm51,census_e100b325};
    const size_t counts[3]={sizeof(census_e1000325)/sizeof(census_e1000325[0]),
        sizeof(census_atnicm51)/sizeof(census_atnicm51[0]),sizeof(census_e100b325)/sizeof(census_e100b325[0])};
    assert(counts[0]==80 && counts[1]==60 && counts[2]==76);
    for(unsigned d=0;d<3;d++) for(size_t i=0;i<counts[d];i++) {
        const struct ndis_export *e=ndis_export_find(table,total,sets[d][i][0],sets[d][i][1],0);
        if(!e || !e->implemented) fprintf(stderr,"unresolved %u %s!%s\n",d,sets[d][i][0],sets[d][i][1]);
        assert(e && e->implemented);
    }
    /* Exact NDIS 5.1 stdcall stack bytes (Microsoft DDK pages cited in the design note). */
    static const struct { const char *name;unsigned bytes; } refused[]={
        {"NdisMRegisterDevice",24},{"NdisMDeregisterDevice",4},{"NdisMSetMiniportSecondary",8},{"NdisMPromoteMiniport",4}};
    for(unsigned i=0;i<4;i++) {
        const struct ndis_export *e=ndis_export_find(table,total,"NDIS.SYS",refused[i].name,0);
        assert(e && e->implemented && e->stack_bytes==refused[i].bytes && e->abi==NDIS_ABI_STDCALL);
    }
}
static void refusal_paths(void)
{
    mp_setup(false);device_refusals=0;refused_driver[0]=0;
    uint32_t dev[6]={mp.wrapper,0x20d000,0x20d100,0x20d200,0x20d300,0x20d400};
    assert(svc(NDIS_OP_NdisMRegisterDevice,dev,6)==NDIS_NOT_SUPPORTED && device_refusals==1 && refused_driver[0]);
    uint32_t handle[1]={0};
    assert(svc(NDIS_OP_NdisMDeregisterDevice,handle,1)==NDIS_FAILURE);
    handle[0]=0x20d400;assert(svc(NDIS_OP_NdisMDeregisterDevice,handle,1)==NDIS_FAILURE);
    handle[0]=mp.adapter;assert(svc(NDIS_OP_NdisMDeregisterDevice,handle,1)==NDIS_FAILURE);
    uint32_t sec[2]={mp.adapter,mp.adapter};
    assert(svc(NDIS_OP_NdisMSetMiniportSecondary,sec,2)==NDIS_NOT_SUPPORTED);
    handle[0]=mp.adapter;assert(svc(NDIS_OP_NdisMPromoteMiniport,handle,1)==NDIS_NOT_SUPPORTED);
    assert(mp.state==NDIS_MP_RUNNING && device_refusals==1); /* refusals never fault or succeed */
}
static void instance_names(void)
{
    mp_setup(false);
    uint16_t text[128];for(unsigned i=0;i<127;i++) text[i]=(uint16_t)('A'+i%26);text[127]=0;
    uint32_t name_at=ndis_nt_pool(&r,0,8+sizeof(text),1),output_at=ndis_nt_pool(&r,0,8,1);
    struct ndis_nt_string name={254,256,name_at+8};
    assert(name_at && output_at && wr(0,name_at,&name,8) && wr(0,name_at+8,text,sizeof(text)));
    ns.instance_string=name_at;uint32_t args[2]={output_at,mp.adapter};
    assert(svc(NDIS_OP_NdisMQueryAdapterInstanceName,args,2)==NDIS_SUCCESS);
    struct ndis_nt_string copy;uint16_t copied[128];
    assert(rd(0,output_at,&copy,8) && copy.length==254 && copy.maximum==256 && copy.buffer!=name.buffer);
    assert(rd(0,copy.buffer,copied,sizeof(copied)) && !memcmp(text,copied,sizeof(text)));
    assert(ndis_nt_free(&r,copy.buffer));
    name.maximum=255;assert(wr(0,name_at,&name,8));
    assert(svc(NDIS_OP_NdisMQueryAdapterInstanceName,args,2)==NDIS_FAILURE);
}
static unsigned live_allocations(void)
{ unsigned count=0;for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) count+=r.allocation[i].live;return count; }
static void configuration_values(void)
{
    mp_setup(false);uint32_t buf=ndis_nt_pool(&r,0,256,1);assert(buf);
    unsigned baseline=live_allocations();uint32_t open[3]={buf,buf+4,mp.config},handle;
    assert(!svc(NDIS_OP_NdisOpenConfiguration,open,3) && rd(0,buf+4,&handle,4) && handle);
    memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=1;ns.parameters=CONFIG;
    struct ndp_parameter *p=&configuration.parameters[0];strcpy(p->key,"adapter/");strcpy(p->name,"v\351");
    const uint16_t keyword[2]={'V',0xc9};struct ndis_nt_string name={4,4,buf+24};
    assert(wr(0,buf+16,&name,8) && wr(0,name.buffer,keyword,sizeof(keyword)));
    uint32_t args[5]={buf,buf+4,handle,buf+16,UINT32_MAX};
    uint32_t returned[5];unsigned index=0;
    for(unsigned type=0;type<=4;type++) {
        if(type==1) continue; /* Registry DWORD produces the integer parameter. */
        p->type=type==0?NDP_DWORD:type==2?NDP_STRING:type==3?NDP_MULTI_STRING:NDP_BINARY;
        const uint8_t source[]={0xe9,0,'x',0,0};
        const uint8_t data[]={0xe9,0,0,0,'x',0,0,0,0,0};
        unsigned bytes=type==0?4:type==2?2:type==3?sizeof(data):0;
        p->bytes=type==0?4:type==2?2:type==3?sizeof(source):0;
        memcpy(p->data,type==0?data:source,p->bytes);
        assert(!svc(NDIS_OP_NdisReadConfiguration,args,5));uint32_t status,value[3];
        assert(rd(0,buf,&status,4) && status==NDIS_SUCCESS && rd(0,buf+4,&returned[index],4));
        assert(rd(0,returned[index],value,sizeof(value)) && value[0]==type);
        if(type<=1) assert(value[1]==0xe9 && !value[2]);
        else {
            assert(value[1]==(type==4?bytes:bytes|(bytes<<16)) && value[2]==returned[index]+16);
            uint8_t copied[16];assert(rd(0,value[2],copied,bytes) && !memcmp(copied,data,bytes));
        }
        index++;
    }
    assert(live_allocations()==baseline+5); /* handle plus four retained values */
    /* A retained registry type without an NDIS representation is an ordinary
     * failed read. It neither consumes a result slot nor faults the adapter. */
    const uint32_t metadata[]={NDP_NONE,NDP_EXPAND_STRING,NDP_DWORD_BIG_ENDIAN,NDP_QWORD,8,9,10,0x38,65535};
    for(unsigned type=0;type<sizeof(metadata)/sizeof(metadata[0]);type++) for(unsigned requested=0;requested<=4;requested++) {
        p->type=metadata[type];p->bytes=p->type==NDP_EXPAND_STRING?2:p->type==NDP_DWORD_BIG_ENDIAN?4:p->type==NDP_QWORD?8:0;
        memset(p->data,0,sizeof(p->data));
        uint32_t sentinel=0x12345678,status,untouched;args[4]=requested;
        assert(wr(0,buf+4,&sentinel,4) && !svc(NDIS_OP_NdisReadConfiguration,args,5));
        assert(rd(0,buf,&status,4) && status==NDIS_FAILURE && rd(0,buf+4,&untouched,4) && untouched==sentinel);
        assert(live_allocations()==baseline+5 && ndis_host_live(&h));
    }
    /* Missing names do not overwrite an output pointer or allocate. */
    const uint16_t absent[2]={'V',0xc8};uint32_t sentinel=0x12345678;
    assert(wr(0,name.buffer,absent,4) && wr(0,buf+4,&sentinel,4));
    assert(!svc(NDIS_OP_NdisReadConfiguration,args,5));uint32_t status,untouched;
    assert(rd(0,buf,&status,4) && status==NDIS_FAILURE && rd(0,buf+4,&untouched,4) && untouched==sentinel);
    assert(live_allocations()==baseline+5);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1) && live_allocations()==baseline);
    for(unsigned i=0;i<32;i++) assert(!ns.config_value[i].address && !ns.config_value[i].handle);
    for(unsigned i=0;i<index;i++) for(unsigned j=0;j<NDIS_NT_ALLOCS;j++)
        assert(!r.allocation[j].live || r.allocation[j].address!=returned[i]);
    assert(ndis_nt_free(&r,buf));
    puts("PASS NT configuration: accented counted names, actual type, integer/string/MULTI_SZ/empty binary, retained lifetime and exact close cleanup");
}
static void config_name(uint32_t buf,const char *text)
{
    uint8_t unicode[256];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),text,strlen(text),unicode,sizeof(unicode),
                             &produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+32};
    assert(wr(0,buf+16,&name,8) && wr(0,buf+32,unicode,(unsigned)produced));
}
static uint32_t config_status(uint32_t buf)
{ uint32_t status;assert(rd(0,buf,&status,4));return status; }
static uint32_t config_root(uint32_t buf)
{
    uint32_t a[3]={buf,buf+4,mp.config},handle;
    assert(!svc(NDIS_OP_NdisOpenConfiguration,a,3) && config_status(buf)==NDIS_SUCCESS && rd(0,buf+4,&handle,4));
    return handle;
}
static uint32_t config_child(uint32_t buf,uint32_t parent,const char *text,uint32_t status)
{
    config_name(buf,text);uint32_t a[4]={buf,parent,buf+16,buf+4},handle=0x12345678;
    assert(wr(0,buf+4,&handle,4) && !svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4));
    assert(config_status(buf)==status && rd(0,buf+4,&handle,4));
    assert(status==NDIS_SUCCESS || handle==0x12345678);return handle;
}
static uint32_t config_read(uint32_t buf,uint32_t handle,const char *text,uint32_t status)
{
    config_name(buf,text);uint32_t a[5]={buf,buf+4,handle,buf+16,UINT32_MAX},value=0x12345678;
    assert(wr(0,buf+4,&value,4) && !svc(NDIS_OP_NdisReadConfiguration,a,5));
    assert(config_status(buf)==status && rd(0,buf+4,&value,4));
    assert(status==NDIS_SUCCESS || value==0x12345678);return value;
}
static void round34_isa_configuration(void)
{
    mp_setup(false);
    struct ndis_cm_assignment isa={.count=3,.item={
        {.type=NDIS_CM_IO,.start=0x300,.length=32},
        {.type=NDIS_CM_IRQ,.start=11,.length=1},
        {.type=NDIS_CM_DMA,.start=3,.length=1}}};
    ns.isa=&isa;
    memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;
    configuration.parameter_count=1;
    struct ndp_parameter *p=&configuration.parameters[0];
    strcpy(p->key,"adapter/NDI\\params\\IoBase");strcpy(p->name,"resc");p->type=NDP_BINARY;p->bytes=4;p->data[0]=2;
    uint32_t buf=ndis_nt_pool(&r,0,512,1);assert(buf);uint32_t handle=config_root(buf),v[3];
    uint32_t at=config_read(buf,handle,"BusType",NDIS_SUCCESS);assert(rd(0,at,v,12) && !v[0] && v[1]==1);
    ns.isa_pnp=true;at=config_read(buf,handle,"InterfaceType",NDIS_SUCCESS);assert(rd(0,at,v,12) && v[1]==14);
    at=config_read(buf,handle,"IoBase",NDIS_SUCCESS);assert(rd(0,at,v,12) && !v[0] && v[1]==0x300);
    config_read(buf,handle,"NoSuchResource",NDIS_FAILURE);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));ns.isa=NULL;ns.isa_pnp=false;
    assert(ndis_nt_free(&r,buf));
    uint32_t object=mp.interrupt_object;assert(!svc(NDIS_OP_NdisMDeregisterInterrupt,&object,1));
    mp.isa_interrupt=true;mp.isa_latched=true;
    uint32_t irq_args[7]={object,mp.adapter,11,11,1,0,0};
    assert(svc(NDIS_OP_NdisMRegisterInterrupt,irq_args,7)==NDIS_FAILURE); /* wrong CM mode */
    irq_args[6]=1;assert(svc(NDIS_OP_NdisMRegisterInterrupt,irq_args,7)==NDIS_SUCCESS && last_isr==0x100000+ISR);
    assert(!svc(NDIS_OP_NdisMDeregisterInterrupt,&object,1));
    irq_args[4]=0;irq_args[5]=1;assert(svc(NDIS_OP_NdisMRegisterInterrupt,irq_args,7)==NDIS_FAILURE); /* no ISR cannot share */
    irq_args[5]=0;assert(svc(NDIS_OP_NdisMRegisterInterrupt,irq_args,7)==NDIS_SUCCESS && !last_isr);
    assert(!svc(NDIS_OP_NdisMDeregisterInterrupt,&object,1) && !irqs);
    puts("PASS round 34 ISA configuration: BusType, InterfaceType, resc and exclusive/latched interrupts use the assigned resources");
}
static void configuration_subkeys(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;
    const char *keys[]={"adapter/Caf\351\\Child","adapter/CAF\311\\Child","adapter/Caf\351Sibling",
                        "adapter/Empty","service/Caf\351\\Only","eventlog/Hidden","adapter/",
                        "adapter/Caf\351\\Child","adapter/"};
    const char *names[]={"Count","Other","Sibling","","Secret","Secret","","NetworkAddress","NetworkAddress"};
    configuration.parameter_count=sizeof(keys)/sizeof(keys[0]);
    for(unsigned i=0;i<configuration.parameter_count;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,keys[i]);strcpy(p->name,names[i]);
        p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)(7+i);
    }
    configuration.parameters[3].type=NDP_PRIVATE_KEY;configuration.parameters[3].bytes=0;configuration.parameters[3].data[0]=0;
    for(unsigned i=7;i<=8;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);p->type=NDP_STRING;p->bytes=13;
        strcpy((char *)p->data,i==7?"020102030405":"020a0b0c0d0e");
    }
    uint32_t buf=ndis_nt_pool(&r,0,512,1);assert(buf);unsigned baseline=live_allocations();
    uint32_t root=config_root(buf),parent=config_child(buf,root,"cAF\311",NDIS_SUCCESS);
    uint32_t child=config_child(buf,parent,"cHILD",NDIS_SUCCESS);
    uint32_t direct=config_child(buf,root,"CAF\311\\CHILD",NDIS_SUCCESS);
    uint32_t indexed_args[5]={buf,parent,0,buf+16,buf+4},indexed;
    struct ndis_nt_string indexed_name;
    assert(!svc(NDIS_OP_NdisOpenConfigurationKeyByIndex,indexed_args,5) && config_status(buf)==NDIS_SUCCESS &&
           rd(0,buf+4,&indexed,4) && rd(0,buf+16,&indexed_name,8) && indexed_name.length==10);
    uint32_t value=config_read(buf,child,"COUNT",NDIS_SUCCESS),v[3];
    assert(rd(0,value,v,12) && v[0]==0 && v[1]==7);
    value=config_read(buf,direct,"other",NDIS_SUCCESS);assert(rd(0,value,v,12) && v[1]==8);
    config_read(buf,parent,"Count",NDIS_FAILURE);config_read(buf,root,"Count",NDIS_FAILURE);
    value=config_read(buf,root,"",NDIS_SUCCESS);assert(rd(0,value,v,12) && v[1]==13);
    config_child(buf,root,"Caf\351Sibling\\Child",NDIS_FAILURE);
    config_child(buf,root,"service\\Caf\351\\Only",NDIS_FAILURE);config_child(buf,root,"Hidden",NDIS_FAILURE);
    const char *bad[]={"","\\Caf\351","Caf\351\\","Caf\351\\\\Child","..","Caf\351\\..\\Empty","Caf\351/Child"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) config_child(buf,root,bad[i],NDIS_FAILURE);
    unsigned before=live_allocations();
    for(unsigned i=0;i<4;i++) {
        uint32_t a[5]={buf,root,i,buf+16,buf+4},enumerated=0x12345678;
        assert(wr(0,buf+4,&enumerated,4) && !svc(NDIS_OP_NdisOpenConfigurationKeyByIndex,a,5));
        assert(config_status(buf)==(i<3?NDIS_SUCCESS:NDIS_FAILURE) && rd(0,buf+4,&enumerated,4));
        if(i==3) { assert(enumerated==0x12345678);continue; }
        struct ndis_nt_string name;uint16_t unicode[64];const char *expected=i==0?"Caf\351":i==1?"Caf\351Sibling":"Empty";
        assert(rd(0,buf+16,&name,8) && name.length==strlen(expected)*2 && name.maximum==name.length+2 &&
               rd(0,name.buffer,unicode,name.maximum));
        for(unsigned j=0;j<strlen(expected);j++) assert(unicode[j]==(uint8_t)expected[j]);assert(!unicode[strlen(expected)]);
        if(i==2) config_read(buf,enumerated,"",NDIS_FAILURE);
        assert(!svc(NDIS_OP_NdisCloseConfiguration,&enumerated,1) && live_allocations()==before);
    }
    /* NetworkAddress obeys the opened key, with retained, separate buffers. */
    for(unsigned i=0;i<2;i++) {
        uint32_t a[4]={buf,buf+4,buf+8,i?root:child},address,length;uint8_t data[6];
        assert(!svc(NDIS_OP_NdisReadNetworkAddress,a,4) && config_status(buf)==NDIS_SUCCESS &&
               rd(0,buf+4,&address,4) && rd(0,buf+8,&length,4) && length==6 && rd(0,address,data,6));
        const uint8_t nested[]={2,1,2,3,4,5},top[]={2,10,11,12,13,14};assert(!memcmp(data,i?top:nested,6));
    }
    /* Closing ancestors never frees a child's handle or result. */
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&parent,1) && !svc(NDIS_OP_NdisCloseConfiguration,&root,1));
    uint16_t retained_name[6];const uint16_t expected_name[]={'C','h','i','l','d',0};
    assert(rd(0,indexed_name.buffer,retained_name,sizeof(retained_name)) && !memcmp(retained_name,expected_name,sizeof(retained_name)));
    config_read(buf,indexed,"Count",NDIS_SUCCESS);
    config_read(buf,child,"Count",NDIS_SUCCESS);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&child,1) && !svc(NDIS_OP_NdisCloseConfiguration,&direct,1) &&
           !svc(NDIS_OP_NdisCloseConfiguration,&indexed,1));
    assert(live_allocations()==baseline);
    /* NT casing can match Unicode lookup spellings outside the stored ACP.
     * Do not convert the lookup to ACP before comparing its uppercase units. */
    memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=1;
    struct ndp_parameter *alias=&configuration.parameters[0];strcpy(alias->key,"adapter/S");strcpy(alias->name,"\265");
    alias->type=NDP_DWORD;alias->bytes=4;alias->data[0]=42;root=config_root(buf);
    struct ndis_nt_string name={2,2,buf+32};uint16_t unicode=0x017f;
    assert(wr(0,buf+16,&name,8) && wr(0,buf+32,&unicode,2));uint32_t open_alias[4]={buf,root,buf+16,buf+4};
    assert(!svc(NDIS_OP_NdisOpenConfigurationKeyByName,open_alias,4) && config_status(buf)==NDIS_SUCCESS && rd(0,buf+4,&child,4));
    unicode=0x03bc;assert(wr(0,buf+32,&unicode,2));uint32_t read_alias[5]={buf,buf+4,child,buf+16,0};
    assert(!svc(NDIS_OP_NdisReadConfiguration,read_alias,5) && config_status(buf)==NDIS_SUCCESS && rd(0,buf+4,&value,4));
    assert(rd(0,value,v,12) && v[1]==42);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1) && !svc(NDIS_OP_NdisCloseConfiguration,&child,1));
    assert(live_allocations()==baseline);
    /* The logical namespace crosses the immutable legacy prefix. */
    memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=NDP_PARAMS;
    for(unsigned i=0;i<NDP_PARAMS;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,"adapter/");
        snprintf(p->name,sizeof(p->name),"P%u",i);p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)i;
    }
    root=config_root(buf);
    const unsigned positions[]={0,95,96,191};
    for(unsigned i=0;i<4;i++) {
        char key[16];snprintf(key,sizeof(key),"p%u",positions[i]);
        value=config_read(buf,root,key,NDIS_SUCCESS);assert(rd(0,value,v,12) && v[1]==positions[i]);
    }
    struct ndp_parameter *last=ndp_parameter_mut(&configuration,NDP_PARAMS-1);
    last->type=NDP_MULTI_STRING;last->bytes=NDP_DATA;memset(last->data,0xe9,NDP_DATA-2);
    last->data[NDP_DATA-2]=last->data[NDP_DATA-1]=0;
    value=config_read(buf,root,"p191",NDIS_SUCCESS);assert(rd(0,value,v,12) && v[0]==3 && (v[1]&65535u)==512);
    uint16_t full[256];assert(rd(0,v[2],full,sizeof(full)) && full[0]==0xe9 && full[253]==0xe9 && !full[254] && !full[255]);
    last->bytes=NDP_DATA+1;config_read(buf,root,"p191",NDIS_FAILURE);
    last->type=NDP_DWORD;last->bytes=4;memset(last->data,0,sizeof(last->data));last->data[0]=191;
    for(unsigned i=5;i<32;i++) config_read(buf,root,"p0",NDIS_SUCCESS);
    config_read(buf,root,"p0",NDIS_RESOURCES);assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1));
    assert(live_allocations()==baseline);
    /* Both subkey services retain a record index in the appended half. */
    strcpy(last->key,"adapter/Late\\Child");root=config_root(buf);
    parent=config_child(buf,root,"Late",NDIS_SUCCESS);child=config_child(buf,parent,"Child",NDIS_SUCCESS);
    uint32_t tail_index[5]={buf,parent,0,buf+16,buf+4};
    assert(!svc(NDIS_OP_NdisOpenConfigurationKeyByIndex,tail_index,5) && config_status(buf)==NDIS_SUCCESS && rd(0,buf+4,&indexed,4));
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&parent,1) && !svc(NDIS_OP_NdisCloseConfiguration,&root,1));
    value=config_read(buf,indexed,"p191",NDIS_SUCCESS);assert(rd(0,value,v,12) && v[1]==191);
    value=config_read(buf,child,"p191",NDIS_SUCCESS);assert(rd(0,value,v,12) && v[1]==191);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&child,1) && !svc(NDIS_OP_NdisCloseConfiguration,&indexed,1));
    assert(live_allocations()==baseline);
    uint32_t handles[16];
    for(unsigned i=0;i<16;i++) handles[i]=config_root(buf);
    uint32_t a[3]={buf,buf+4,mp.config};assert(!svc(NDIS_OP_NdisOpenConfiguration,a,3) && config_status(buf)==NDIS_FAILURE);
    for(unsigned i=0;i<16;i++) assert(!svc(NDIS_OP_NdisCloseConfiguration,handles+i,1));
    assert(live_allocations()==baseline && ndis_nt_free(&r,buf));
    puts("PASS NT subkeys: implicit/empty/relative keys, deduplicated enumeration, scoped names/network addresses, independent lifetimes, 192 values, 512-byte conversion, 16 handles and 32 retained results");
}
static void configuration_network_address(void)
{
    const char *texts[]={"000000000000","010203040506","02-11-22-33-44-55","12","1234","","---","0","zz","00ff0","\200"};
    const unsigned lengths[]={6,6,6,1,2,0,0,0,0,0,0};
    for(unsigned test=0;test<sizeof(texts)/sizeof(texts[0])+4;test++) {
        mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;
        configuration.parameter_count=1;struct ndp_parameter *p=&configuration.parameters[0];
        strcpy(p->key,"adapter/");strcpy(p->name,"NetworkAddress");p->type=NDP_STRING;
        unsigned length=0;
        if(test<sizeof(texts)/sizeof(texts[0])) { strcpy((char *)p->data,texts[test]);p->bytes=(uint32_t)strlen(texts[test])+1;length=lengths[test]; }
        else if(test==11) { memset(p->data,'a',254);p->data[254]=0;p->bytes=255;length=127; }
        else if(test==12) { p->type=NDP_DWORD;p->bytes=4; }
        else if(test==13) { p->type=NDP_NONE;p->bytes=0; }
        else configuration.parameter_count=0;
        uint32_t buf=ndis_nt_pool(&r,0,32,1);assert(buf);unsigned baseline=live_allocations();
        uint32_t root=config_root(buf),a[4]={buf,buf+4,buf+8,root},sentinels[2]={0x12345678,0x87654321},outputs[2];
        assert(wr(0,buf+4,sentinels,8) && !svc(NDIS_OP_NdisReadNetworkAddress,a,4));
        assert(config_status(buf)==(length?NDIS_SUCCESS:NDIS_FAILURE) && rd(0,buf+4,outputs,8));
        if(length) {
            uint8_t data[127];assert(outputs[1]==length && rd(0,outputs[0],data,length));
            if(test==0) { for(unsigned i=0;i<length;i++) assert(!data[i]); }
            if(test==1) { for(unsigned i=0;i<length;i++) assert(data[i]==i+1); }
            if(test==2) { static const uint8_t expected[]={2,0x11,0x22,0x33,0x44,0x55};assert(!memcmp(data,expected,6)); }
            if(test==3 || test==4) assert(data[0]==0x12 && (length==1 || data[1]==0x34));
            if(test==11) { for(unsigned i=0;i<length;i++) assert(data[i]==0xaa); }
            assert(live_allocations()==baseline+2);
        } else assert(!memcmp(outputs,sentinels,8) && live_allocations()==baseline+1 && ndis_host_live(&h));
        assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1) && live_allocations()==baseline && ndis_nt_free(&r,buf));
    }
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;configuration.parameter_count=1;
    struct ndp_parameter *p=&configuration.parameters[0];strcpy(p->key,"adapter/");strcpy(p->name,"NetworkAddress");
    p->type=NDP_STRING;p->bytes=13;strcpy((char *)p->data,"000000000000");
    uint32_t buf=ndis_nt_pool(&r,0,32,1);assert(buf);unsigned baseline=live_allocations();
    uint32_t root=config_root(buf),a[4]={buf,buf+4,buf+8,root};
    for(unsigned i=0;i<32;i++) assert(!svc(NDIS_OP_NdisReadNetworkAddress,a,4) && config_status(buf)==NDIS_SUCCESS);
    uint32_t saved[2],out[2];assert(rd(0,buf+4,saved,8));
    assert(!svc(NDIS_OP_NdisReadNetworkAddress,a,4) && config_status(buf)==NDIS_RESOURCES && rd(0,buf+4,out,8) && !memcmp(saved,out,8));
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1) && live_allocations()==baseline && ndis_nt_free(&r,buf));
    puts("PASS NT network address: zero/multicast/arbitrary lengths, hyphens, 127-byte decode, ordinary refusal without output/allocation, 32 results and exact close cleanup");
}
static void configuration_faults(void)
{
    for(unsigned test=0;test<11;test++) {
        mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;
        configuration.parameter_count=1;strcpy(configuration.parameters[0].key,"adapter/Empty");
        configuration.parameters[0].type=NDP_PRIVATE_KEY;
        uint32_t buf=ndis_nt_pool(&r,0,512,1);assert(buf);uint32_t root=config_root(buf);
        config_name(buf,"Empty");uint32_t a[5]={buf,root,buf+16,buf+4,0};
        if(test==0) { assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1));svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4); }
        if(test==1) { assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1));svc(NDIS_OP_NdisCloseConfiguration,&root,1); }
        if(test==2) { h.irql=2;svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4); }
        if(test==3 || test==7 || test==9) {
            struct ndis_nt_string text={(uint16_t)(test==7?258:3),test==9?2:512,buf+32};
            assert(wr(0,buf+16,&text,8));svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4);
        }
        if(test==4 || test==5 || test==6) {
            uint16_t text[2]={(uint16_t)(test==4?0xd800:test==5?0x4e00:'E'),0};
            struct ndis_nt_string name={test==6?4:2,4,buf+32};
            assert(wr(0,buf+16,&name,8) && wr(0,buf+32,text,4));svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4);
            if(test!=4) {
                assert(config_status(buf)==NDIS_FAILURE && h.state==NDIS_HOST_LIVE);
                assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1) && ndis_nt_free(&r,buf));continue;
            }
        }
        if(test==8) { a[2]=0;a[3]=buf+16;a[4]=1;svc(NDIS_OP_NdisOpenConfigurationKeyByIndex,a,5); }
        if(test==10) { a[1]=1;svc(NDIS_OP_NdisOpenConfigurationKeyByName,a,4); }
        assert(mp.state==NDIS_MP_FAILED && h.state!=NDIS_HOST_LIVE);
    }
    puts("PASS NT configuration containment: stale/foreign handles, wrong IRQL, malformed counted UTF-16, invalid outputs; missing unrepresentable/embedded-NUL names stay ordinary failures");
}
static void original_package_services(void)
{
    for(unsigned fault=0;fault<8;fault++) {
        mp_setup(false);
        /* This query has no argument vector and describes CiukiOS's UP host. */
        assert(ndis_service(&ns,NDIS_OP_NdisSystemProcessorCount,0)==1);
        uint32_t source_at=ndis_nt_pool(&r,0,8,1),dest_at=ndis_nt_pool(&r,0,8,1);
        uint32_t input_at=ndis_nt_pool(&r,0,8,1),output_at=ndis_nt_pool(&r,0,8,1);
        uint16_t text[3]={'A',0,'B'};uint8_t canary[8];memset(canary,0xcc,sizeof(canary));
        struct ndis_nt_string source={6,6,input_at},dest={0,8,output_at};
        if(fault==1) dest.maximum=3; /* no space for data + terminator */
        if(fault==2) source.length=5; /* malformed UTF-16 count */
        if(fault==3) text[0]=0x100; /* valid but outside CP1252 */
        if(fault==5) { text[0]=0x20ac;text[2]=0xe9; }
        if(fault==6) text[0]=0xd800; /* unpaired high surrogate */
        if(fault==7) text[0]=0xdc00; /* unpaired low surrogate */
        if(fault==4) dest.buffer=input_at; /* caller buffers overlap */
        assert(wr(0,source_at,&source,8) && wr(0,dest_at,&dest,8) &&
               wr(0,input_at,text,sizeof(text)) && wr(0,output_at,canary,sizeof(canary)));
        uint32_t args[2]={dest_at,source_at};
        if(!fault || fault==5) {
            assert(svc(NDIS_OP_NdisUnicodeStringToAnsiString,args,2)==0);
            assert(rd(0,dest_at,&dest,8) && dest.length==3 && dest.maximum==8);
            uint8_t converted[8];assert(rd(0,output_at,converted,sizeof(converted)));
            const uint8_t expected[4]={fault==5?0x80:'A',0,fault==5?0xe9:'B',0};
            assert(!memcmp(converted,expected,4) && converted[4]==0xcc);
        } else {
            assert(svc(NDIS_OP_NdisUnicodeStringToAnsiString,args,2)==NDIS_FAILURE && h.state==NDIS_HOST_QUARANTINED);
            assert(!memcmp(memory+(output_at-0x200000),canary,sizeof(canary)));
        }
    }
}
/* Round 10: services the Marvell/SysKonnect yk51x86.sys imports. */
static void list_time_work_services(void)
{
    for(unsigned fault=0;fault<4;fault++) {
        mp_setup(false);
        uint32_t token;struct ndis_host_event e;
        assert(ndis_host_enqueue(&h,NDIS_HOST_PASSIVE,0x100000,0,now/10,&token) && ndis_host_take(&h,now/10,&e));
        uint32_t lock=ndis_nt_pool(&r,0,8,1),head=ndis_nt_pool(&r,0,8,1),one=ndis_nt_pool(&r,0,8,1),two=ndis_nt_pool(&r,0,8,1);
        uint32_t a[3]={lock},links[2]={head,head};
        assert(!svc(NDIS_OP_NdisAllocateSpinLock,a,1) && wr(0,head,links,8));
        uint32_t insert[3]={head,one,lock},remove[2]={head,lock},v[2];
        if(fault==1) { uint32_t bad[2]={two,two};assert(wr(0,head,bad,8) && wr(0,two,bad,8)); } /* Flink->Blink mismatch */
        if(fault==2) { h.irql=3; }
        if(fault==3) insert[2]=lock+16; /* uninitialized lock */
        if(fault) {
            assert(svc(NDIS_OP_NdisInterlockedInsertHeadList,insert,3)==NDIS_FAILURE && h.state==NDIS_HOST_QUARANTINED);
            continue;
        }
        assert(svc(NDIS_OP_NdisInterlockedInsertHeadList,insert,3)==0); /* empty list: NULL */
        assert(rd(0,head,v,8) && v[0]==one && v[1]==one && rd(0,one,v,8) && v[0]==head && v[1]==head);
        insert[1]=two;assert(svc(NDIS_OP_NdisInterlockedInsertHeadList,insert,3)==one);
        assert(rd(0,head,v,8) && v[0]==two && v[1]==one && rd(0,two,v,8) && v[0]==one && v[1]==head);
        assert(rd(0,one,v,8) && v[1]==two && !h.irql && !r.lock[0].held);
        assert(svc(NDIS_OP_NdisInterlockedRemoveHeadList,remove,2)==two);
        assert(rd(0,head,v,8) && v[0]==one && v[1]==one && rd(0,one,v,8) && v[1]==head);
        assert(svc(NDIS_OP_NdisInterlockedRemoveHeadList,remove,2)==one);
        assert(rd(0,head,v,8) && v[0]==head && v[1]==head);
        assert(svc(NDIS_OP_NdisInterlockedRemoveHeadList,remove,2)==0 && !h.irql && !r.lock[0].held);
        /* KeQuerySystemTime semantics: NT epoch time of day. */
        uint32_t when=ndis_nt_pool(&r,0,8,1);assert(!svc(NDIS_OP_NdisGetCurrentSystemTime,&when,1));
        uint64_t got;assert(rd(0,when,&got,8) && got==wall+5);
        /* NdisScheduleWorkItem: NDIS_WORK_ITEM {Context, Routine, reserved}. */
        uint32_t item=ndis_nt_pool(&r,0,40,1),work[2]={0x1234,0x100000+HANG};assert(wr(0,item,work,8));
        assert(svc(NDIS_OP_NdisScheduleWorkItem,&item,1)==NDIS_SUCCESS);
        bool queued=false;
        for(unsigned i=0;i<64;i++) if(calls[i].live && calls[i].kind==NDIS_HOST_PASSIVE && calls[i].fn==0x100000+HANG &&
            calls[i].args[0]==item && calls[i].args[1]==0x1234) queued=true;
        assert(queued && h.state==NDIS_HOST_LIVE);
    }
    puts("PASS NDIS InsertHead/RemoveHead lists, NdisGetCurrentSystemTime and NdisScheduleWorkItem, three contained list faults");
}
static uint32_t open_named(const char *text,uint32_t *handle,uint32_t *length)
{
    unsigned n=(unsigned)strlen(text);uint32_t at=ndis_nt_pool(&r,0,8+2*n+12,1);assert(at);
    struct ndis_nt_string str={(uint16_t)(2*n),(uint16_t)(2*n),at+20};assert(wr(0,at,&str,8));
    for(unsigned i=0;i<n;i++) { uint16_t c=(uint8_t)text[i];assert(wr(0,at+20+2*i,&c,2)); }
    uint32_t sentinel=0x77777777;assert(wr(0,at+8,&sentinel,4) && wr(0,at+12,&sentinel,4) && wr(0,at+16,&sentinel,4));
    uint32_t args[6]={at+8,at+12,at+16,at,UINT32_MAX,UINT32_MAX};
    assert(!svc(NDIS_OP_NdisOpenFile,args,6));
    uint32_t status;assert(rd(0,at+8,&status,4) && rd(0,at+12,handle,4) && rd(0,at+16,length,4));
    return status;
}
/* Round 11: a common buffer larger than the initial pool comes from one
 * physically contiguous expansion run (Yukon RX buffers, 256 x 1536 bytes). */
static void shared_memory_growth(void)
{
    mp_setup(false);
    memset(expansion_mapped,0,sizeof(expansion_mapped));model_budget=256;model_committed=grows=shrinks=0;
    next_physical=0x1000000;shrink_fails=false;
    r.ops.grow=model_grow;r.ops.shrink=model_shrink;r.ops.store=model_store;
    assert(ndis_nt_pool_window(&r,WINDOW_BASE,WINDOW_BYTES));
    mp.attributes_set=true;mp.attributes|=NDIS_BUS_MASTER;
    uint32_t out=ndis_nt_pool(&r,0,16,1),va=0,physical[2]={0,0},run_physical=0;
    uint32_t a[5]={mp.adapter,393216,1,out,out+4};
    assert(!svc(NDIS_OP_NdisMAllocateSharedMemory,a,5) && rd(0,out,&va,4) && rd(0,out+4,physical,8));
    assert(va>=WINDOW_BASE && !(va&4095) && !physical[1] && model_committed==96 && grows==1);
    assert(ndis_nt_pool_physical(&r,va,393216,&run_physical,NULL) && run_physical==physical[0]);
    assert(wr(0,va+393215,"x",1));
    uint32_t f[6]={mp.adapter,393216,1,va,physical[0],0};
    assert(!svc(NDIS_OP_NdisMFreeSharedMemory,f,6) && model_committed==0 && shrinks==1);
    assert(ndis_nt_free(&r,out) && ndis_nt_pool_release(&r) && store_live==0 && ndis_host_live(&h));
    puts("PASS NDIS shared memory: a 384 KiB common buffer from one contiguous expansion run, returned at free");
}
static void file_and_packet_stack_services(void)
{
    mp_setup(false);uint32_t handle,length,status,mapped,out=ndis_nt_pool(&r,0,8,1);
    assert(open_named("AcpiAsf.bin",&handle,&length)==NDIS_SUCCESS && handle && length==14);
    uint32_t map[3]={out,out+4,handle};
    assert(!svc(NDIS_OP_NdisMapFile,map,3) && rd(0,out,&status,4) && status==NDIS_SUCCESS && rd(0,out+4,&mapped,4));
    uint8_t contents[14];assert(rd(0,mapped,contents,14) && !memcmp(contents,"ASF!\x2a\0\0\0table",14));
    assert(!svc(NDIS_OP_NdisMapFile,map,3) && rd(0,out,&status,4) && status==NDIS_ALREADY_MAPPED);
    assert(!svc(NDIS_OP_NdisUnmapFile,&handle,1) && !svc(NDIS_OP_NdisMapFile,map,3) && rd(0,out,&status,4) && !status);
    assert(open_named("sub\\fw.bin",&handle,&length)==NDIS_SUCCESS && length==2);
    assert(!svc(NDIS_OP_NdisCloseFile,&handle,1));
    assert(open_named("missing.bin",&handle,&length)==NDIS_FILE_NOT_FOUND && !handle && !length);
    assert(open_named("..\\AcpiAsf.bin",&handle,&length)==NDIS_FILE_NOT_FOUND && !handle);
    assert(open_named("sub\\\\fw.bin",&handle,&length)==NDIS_FILE_NOT_FOUND);
    assert(open_named("C:AcpiAsf.bin",&handle,&length)==NDIS_FILE_NOT_FOUND);
    assert(open_named("empty.bin",&handle,&length)==NDIS_ERROR_READING_FILE && !handle);
    assert(open_named("broken.bin",&handle,&length)==NDIS_ERROR_READING_FILE);
    assert(open_named("big.bin",&handle,&length)==NDIS_RESOURCES && !handle);
    file_reads=0;assert(open_named("flaky.bin",&handle,&length)==NDIS_ERROR_READING_FILE && !handle);
    uint32_t handles[3];
    for(unsigned i=0;i<3;i++) assert(open_named("AcpiAsf.bin",&handles[i],&length)==NDIS_SUCCESS);
    assert(open_named("AcpiAsf.bin",&handle,&length)==NDIS_RESOURCES); /* four open files */
    for(unsigned i=0;i<3;i++) assert(!svc(NDIS_OP_NdisCloseFile,&handles[i],1));
    handle=map[2];assert(!svc(NDIS_OP_NdisCloseFile,&handle,1));
    unsigned host_owned=0;
    for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r.allocation[i].live && r.allocation[i].host) host_owned++;
    assert(!host_owned && h.state==NDIS_HOST_LIVE); /* every content and handle released */
    /* NDIS 5.1 packet stack: one zeroed location per host descriptor. */
    uint32_t pool_args[4]={out,out+4,4,16};assert(!svc(NDIS_OP_NdisAllocatePacketPool,pool_args,4));
    uint32_t pool;assert(rd(0,out+4,&pool,4));
    uint32_t alloc_args[3]={out,out+4,pool};assert(!svc(NDIS_OP_NdisAllocatePacket,alloc_args,3));
    uint32_t packet;assert(rd(0,out+4,&packet,4) && packet);
    uint32_t stack_args[2]={packet,out};uint8_t remaining=0;uint32_t stack=svc(NDIS_OP_NdisIMGetCurrentPacketStack,stack_args,2);
    assert(stack>packet && rd(0,out,&remaining,1) && remaining==1);
    uint8_t reserved[NDIS_PACKET_STACK_BYTES],zero[NDIS_PACKET_STACK_BYTES]={0};
    assert(rd(0,stack,reserved,sizeof(reserved)) && !memcmp(reserved,zero,sizeof(zero)));
    bool inside=false;
    for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r.allocation[i].live && r.allocation[i].address==packet)
        inside=stack+NDIS_PACKET_STACK_BYTES==packet+r.allocation[i].bytes;
    assert(inside && h.state==NDIS_HOST_LIVE);
    puts("PASS NDIS files: package/drivers-directory source, map/unmap/close, statuses, four handles; NdisIMGetCurrentPacketStack location");
    for(unsigned fault=0;fault<5;fault++) {
        mp_setup(false);out=ndis_nt_pool(&r,0,8,1);
        if(fault==0) { h.irql=2;uint32_t a[6]={out,out,out,out,0,0};assert(svc(NDIS_OP_NdisOpenFile,a,6)==NDIS_FAILURE); }
        if(fault==1) { uint32_t a[3]={out,out+4,0x5000};assert(svc(NDIS_OP_NdisMapFile,a,3)==NDIS_FAILURE); }
        if(fault==2) { assert(open_named("AcpiAsf.bin",&handle,&length)==NDIS_SUCCESS);
                       uint32_t a[3]={0,0,0};
                       for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r.allocation[i].live && r.allocation[i].host && r.allocation[i].bytes==16) a[0]=r.allocation[i].address;
                       assert(a[0] && svc(NDIS_OP_NdisFreeMemory,a,3)==NDIS_FAILURE); /* host-owned contents */ }
        if(fault==3) { uint32_t a[2]={out,out+4};assert(svc(NDIS_OP_NdisIMGetCurrentPacketStack,a,2)==NDIS_FAILURE); }
        if(fault==4) { assert(open_named("AcpiAsf.bin",&handle,&length)==NDIS_SUCCESS);
                       assert(!svc(NDIS_OP_NdisCloseFile,&handle,1) && svc(NDIS_OP_NdisCloseFile,&handle,1)==NDIS_FAILURE); }
        assert(h.state==NDIS_HOST_QUARANTINED);
    }
    puts("PASS NDIS file/packet-stack faults: IRQL, foreign handles, freeing host contents, foreign packet, double close");
}
/* fx-ndis round 19: the NDIS exports the pack's miniports import (ReactOS
 * 0.4.15 drivers/network/ndis semantics). */
static uint32_t r19_buffer(uint32_t pool,uint32_t data,uint32_t bytes)
{
    uint32_t out=ndis_nt_pool(&r,0,8,1),a[5]={out,out+4,pool,data,bytes},b,status;
    assert(!svc(NDIS_OP_NdisAllocateBuffer,a,5) && rd(0,out,&status,4) && !status && rd(0,out+4,&b,4) && b);
    return b;
}
static void r19_chain(uint32_t packet,const uint32_t *buffers,unsigned n)
{
    struct ndis_packet32 p;assert(rd(0,packet,&p,56));
    p.head=n?buffers[0]:0;p.tail=n?buffers[n-1]:0;p.valid=1;
    for(unsigned i=0;i<n;i++) { struct ndis_nt_mdl32 m;assert(rd(0,buffers[i],&m,sizeof(m)));m.next=i+1<n?buffers[i+1]:0;assert(wr(0,buffers[i],&m,sizeof(m))); }
    assert(wr(0,packet,&p,56));
}
static void round19_services(void)
{
    mp_setup(false);uint32_t out=ndis_nt_pool(&r,0,32,1),status,pool,packet;
    /* Packet pools: Ex adds the overflow descriptors (clamped to 0xffff);
     * more than 64 descriptors and an empty pool are accepted. */
    uint32_t ex[5]={out,out+4,200,100,16};
    assert(!svc(NDIS_OP_NdisAllocatePacketPoolEx,ex,5) && rd(0,out,&status,4) && !status && rd(0,out+4,&pool,4) && pool);
    int p=-1;for(unsigned i=0;i<16;i++) if(ns.pool[i].live && ns.pool[i].handle==pool) p=(int)i;
    assert(p>=0 && ns.pool[p].maximum==300 && ns.pool[p].protocol==16);
    uint32_t alloc[3]={out,out+4,pool};assert(!svc(NDIS_OP_NdisAllocatePacket,alloc,3) && rd(0,out+4,&packet,4) && packet);
    assert(svc(NDIS_OP_NdisPacketPoolUsage,&pool,1)==1 && svc(NDIS_OP_NdisGetPoolFromPacket,&packet,1)==pool);
    uint32_t big[5]={out,out+4,0x10000,0,0};assert(!svc(NDIS_OP_NdisAllocatePacketPoolEx,big,5) && rd(0,out,&status,4) && status==NDIS_RESOURCES);
    uint32_t clamp[5]={out,out+4,0xff00,0x200,0},clamped;
    assert(!svc(NDIS_OP_NdisAllocatePacketPoolEx,clamp,5) && rd(0,out,&status,4) && !status && rd(0,out+4,&clamped,4));
    for(unsigned i=0;i<16;i++) if(ns.pool[i].live && ns.pool[i].handle==clamped) assert(ns.pool[i].maximum==0xffff);
    uint32_t wide[4]={out,out+4,256,16};assert(!svc(NDIS_OP_NdisAllocatePacketPool,wide,4) && rd(0,out,&status,4) && !status);
    uint32_t none[5]={out,out+4,0,0,0},empty;
    assert(!svc(NDIS_OP_NdisAllocatePacketPoolEx,none,5) && rd(0,out,&status,4) && !status && rd(0,out+4,&empty,4) && empty);
    uint32_t from_empty[3]={out,out+4,empty};assert(!svc(NDIS_OP_NdisAllocatePacket,from_empty,3) && rd(0,out,&status,4) && status==NDIS_RESOURCES);
    /* Buffers and chains. */
    uint32_t bp[3]={out,out+4,8},bpool;assert(!svc(NDIS_OP_NdisAllocateBufferPool,bp,3) && rd(0,out+4,&bpool,4));
    uint32_t data=ndis_nt_pool(&r,0,8192,2);
    uint8_t bytes[64];for(unsigned i=0;i<64;i++) bytes[i]=(uint8_t)i;assert(wr(0,data,bytes,64));
    uint32_t b[3]={r19_buffer(bpool,data,10),r19_buffer(bpool,data+10,20),r19_buffer(bpool,data+4090,30)};
    r19_chain(packet,b,3);
    uint32_t first[5]={packet,out,out+4,out+8,out+12},v[4];
    assert(!svc(NDIS_OP_NdisGetFirstBufferFromPacket,first,5) && rd(0,out,v,16) && v[0]==b[0] && v[1]==data && v[2]==10 && v[3]==60);
    uint32_t safe[6]={packet,out,out+4,out+8,out+12,32};
    assert(!svc(NDIS_OP_NdisGetFirstBufferFromPacketSafe,safe,6) && rd(0,out,v,16) && v[0]==b[0] && v[3]==60);
    assert(svc(NDIS_OP_NdisBufferVirtualAddress,&b[1],1)==data+10);
    uint32_t span[2]={b[2],out};assert(!svc(NDIS_OP_NdisGetBufferPhysicalArraySize,span,2) && rd(0,out,v,4) && v[0]==2); /* crosses a page */
    span[0]=b[0];assert(!svc(NDIS_OP_NdisGetBufferPhysicalArraySize,span,2) && rd(0,out,v,4) && v[0]==1);
    /* Copy 25 bytes from offset 5 of the 10+20+30 chain into a packet of two
     * 16-byte buffers at offset 3: both chains are crossed. */
    uint32_t packet2;assert(!svc(NDIS_OP_NdisAllocatePacket,alloc,3) && rd(0,out+4,&packet2,4));
    uint32_t target=ndis_nt_pool(&r,0,64,3);uint8_t fill[64];memset(fill,0xee,64);assert(wr(0,target,fill,64));
    uint32_t c[2]={r19_buffer(bpool,target,16),r19_buffer(bpool,target+32,16)};r19_chain(packet2,c,2);
    uint32_t copy[6]={packet2,3,25,packet,5,out};
    assert(!svc(NDIS_OP_NdisCopyFromPacketToPacket,copy,6) && rd(0,out,v,4) && v[0]==25);
    uint8_t got[64];assert(rd(0,target,got,64));
    assert(got[2]==0xee && got[3]==5 && got[7]==9 && got[8]==10 && got[15]==17 && got[16]==0xee && got[32]==18 && got[43]==29 && got[44]==0xee);
    uint32_t copy_safe[7]={packet2,0,100,packet,58,out,32};
    assert(!svc(NDIS_OP_NdisCopyFromPacketToPacketSafe,copy_safe,7) && rd(0,out,v,4) && v[0]==2); /* the source's last two bytes */
    copy_safe[4]=60;assert(!svc(NDIS_OP_NdisCopyFromPacketToPacketSafe,copy_safe,7) && rd(0,out,v,4) && v[0]==0); /* offset past the chain */
    /* NdisUnchainBufferAtBack: tail moves back, the last buffer leaves. */
    uint32_t unchain[2]={packet,out};struct ndis_packet32 pk;
    assert(!svc(NDIS_OP_NdisUnchainBufferAtBack,unchain,2) && rd(0,out,v,4) && v[0]==b[2]);
    assert(rd(0,packet,&pk,56) && pk.head==b[0] && pk.tail==b[1] && !pk.valid);
    struct ndis_nt_mdl32 m;assert(rd(0,b[1],&m,sizeof(m)) && !m.next);
    assert(!svc(NDIS_OP_NdisUnchainBufferAtBack,unchain,2) && rd(0,out,v,4) && v[0]==b[1]);
    assert(!svc(NDIS_OP_NdisUnchainBufferAtBack,unchain,2) && rd(0,out,v,4) && v[0]==b[0] && rd(0,packet,&pk,56) && !pk.head && !pk.tail);
    assert(!svc(NDIS_OP_NdisUnchainBufferAtBack,unchain,2) && rd(0,out,v,4) && !v[0]);
    /* Strings. */
    uint32_t text=ndis_nt_pool(&r,0,16,4),str=ndis_nt_pool(&r,0,8,5),ustr=ndis_nt_pool(&r,0,8,6);
    assert(wr(0,text,"Net\xe9",5));
    uint32_t ia[2]={str,text};assert(!svc(NDIS_OP_NdisInitAnsiString,ia,2));
    struct ndis_nt_string s8;assert(rd(0,str,&s8,8) && s8.length==4 && s8.maximum==5 && s8.buffer==text);
    uint32_t is[2]={ustr,text};assert(!svc(NDIS_OP_NdisInitializeString,is,2));
    struct ndis_nt_string su;assert(rd(0,ustr,&su,8) && su.length==8 && su.maximum==10 && su.buffer);
    uint16_t w[5];assert(rd(0,su.buffer,w,10) && w[0]=='N' && w[3]==0xe9 && !w[4]);
    uint32_t fixed=ndis_nt_pool(&r,0,8,7);struct ndis_nt_string sf={0,4,ndis_nt_pool(&r,0,4,8)};assert(wr(0,fixed,&sf,8));
    uint32_t a2u[2]={fixed,str};assert(svc(NDIS_OP_NdisAnsiStringToUnicodeString,a2u,2)==0x80000005u); /* too small */
    sf.maximum=10;sf.buffer=ndis_nt_pool(&r,0,10,9);assert(wr(0,fixed,&sf,8));
    assert(!svc(NDIS_OP_NdisAnsiStringToUnicodeString,a2u,2) && rd(0,fixed,&sf,8) && sf.length==8);
    uint32_t iu[2]={str,su.buffer};assert(!svc(NDIS_OP_NdisInitUnicodeString,iu,2));
    assert(rd(0,str,&s8,8) && s8.length==8 && s8.maximum==10 && s8.buffer==su.buffer);
    /* Up time in milliseconds of the monotonic clock. */
    uint64_t saved=now;now=987654321ull;assert(!svc(NDIS_OP_NdisGetSystemUpTime,&out,1) && rd(0,out,v,4) && v[0]==98765);now=saved;
    /* NdisMRemoveMiniport records the request (installed.c halts). */
    unsigned before=records;assert(svc(NDIS_OP_NdisMRemoveMiniport,&mp.adapter,1)==NDIS_SUCCESS && mp.remove_requested && records==before+1);
    assert(svc(NDIS_OP_NdisMRemoveMiniport,&mp.adapter,1)==NDIS_SUCCESS && records==before+1 && h.state==NDIS_HOST_LIVE);
    puts("PASS NDIS round 19: PacketPoolEx/usage/pool-of-packet, wide and empty pools, first buffer, virtual address, span, "
         "copy across chains, unchain at back, ANSI/Unicode init and conversion, up time, NdisMRemoveMiniport");
    for(unsigned fault=0;fault<5;fault++) {
        mp_setup(false);out=ndis_nt_pool(&r,0,32,1);
        if(fault==0) { uint32_t foreign=0x20f000;assert(svc(NDIS_OP_NdisPacketPoolUsage,&foreign,1)==NDIS_FAILURE); }
        if(fault==1) { uint32_t forged=ndis_nt_pool(&r,0,28,1);assert(svc(NDIS_OP_NdisBufferVirtualAddress,&forged,1)==NDIS_FAILURE); }
        if(fault==2) { uint32_t a[4]={out,out+4,4,16},pl,pk2;assert(!svc(NDIS_OP_NdisAllocatePacketPool,a,4) && rd(0,out+4,&pl,4));
                       uint32_t al[3]={out,out+4,pl};assert(!svc(NDIS_OP_NdisAllocatePacket,al,3) && rd(0,out+4,&pk2,4));
                       uint32_t bpa[3]={out,out+4,4},bpl;assert(!svc(NDIS_OP_NdisAllocateBufferPool,bpa,3) && rd(0,out+4,&bpl,4));
                       uint32_t d=ndis_nt_pool(&r,0,16,1),x=r19_buffer(bpl,d,16),y=r19_buffer(bpl,d,8),chain[2]={x,y};
                       r19_chain(pk2,chain,2);struct ndis_nt_mdl32 my;assert(rd(0,y,&my,sizeof(my)));my.next=x;assert(wr(0,y,&my,sizeof(my))); /* cycle */
                       uint32_t f[5]={pk2,out,out+4,out+8,out+12};assert(svc(NDIS_OP_NdisGetFirstBufferFromPacket,f,5)==NDIS_FAILURE); }
        if(fault==3) { uint32_t wrong=mp.adapter+4;assert(svc(NDIS_OP_NdisMRemoveMiniport,&wrong,1)==NDIS_FAILURE); }
        if(fault==4) { uint32_t a[2]={out,0xbffffff0};assert(svc(NDIS_OP_NdisInitAnsiString,a,2)==NDIS_FAILURE); }
        assert(h.state==NDIS_HOST_QUARANTINED);
    }
    puts("PASS NDIS round 19 faults: foreign pool, untracked buffer, buffer cycle, foreign adapter handle, unreadable string");
}
static void power_sleep_test(void)
{
    mp_setup(false);
    assert(!ndis_mp_power_ready(&mp));
    mp.supported[mp.supported_count++]=0xfd010102u;
    mp.supported[mp.supported_count++]=0xfd010103u;
    assert(ndis_mp_power_ready(&mp));
    for (unsigned cycle=0;cycle<2;cycle++) {
        assert(ndis_mp_power(&mp,true)==-11);
        for (unsigned n=0;n<20 && mp.power_phase!=4;n++) tick();
        assert(mp.power_phase==4 && mp.tx_blocked && !ndis_mp_power(&mp,true));
        tick(); assert(mp.power_phase==4);
        assert(ndis_mp_power(&mp,false)==-11);
        for (unsigned n=0;n<20 && mp.power_phase;n++) tick();
        assert(!mp.power_phase && !mp.tx_blocked && !ndis_mp_power(&mp,false));
    }
    puts("PASS synthetic NDIS G11B: advertised power OIDs required, QUERY D3 then SET D3, asleep callback gate, D0 restart without Halt");
}
static bool activation_previous(void *ctx) { (void)ctx;return false; }
static int activation_begin(void *ctx) { (void)ctx;attempt_marker=true;return 1; }
static int activation_clear(void *ctx) { (void)ctx;attempt_marker=false;return 1; }
static int activation_start(void *ctx) { (void)ctx;assert(attempt_marker);return ndis_mp_start(&mp,0x20d000,0x20d100); }
static int activation_initialized(void *ctx) { (void)ctx;return mp.state==NDIS_MP_FAILED?-1:mp.state==NDIS_MP_RUNNING; }
static void activation_stop(void *ctx,const char *why) { (void)ctx;ndis_mp_fault(&mp,why); }
static int activation_admin(void *ctx,bool enabled)
{
    (void)ctx;assert(attempt_marker);uint32_t filter=enabled?9:0;
    mp.admin_transition=true;
    assert(ndis_mp_oid(&mp,true,0x1010e,&filter,4));
    for(unsigned i=0;i<200 && mp.control.live;i++) tick();
    mp.admin_transition=false;mp.admin_disabled=!enabled;
    return !mp.control.live && mp.control.status==NDIS_SUCCESS;
}
static void functional_admission(void)
{
    struct ndis_activation a={0};
    const struct ndis_activation_ops ops={0,activation_previous,activation_begin,activation_clear,activation_start,activation_initialized,activation_admin,activation_stop};
    defer_start=true;mp_setup(false);defer_start=false;admission=&a;
    assert(ndis_activation_start(&a,&ops,now/10));
    for(unsigned i=0;i<200 && a.state==NDIS_ACT_STARTING;i++) { tick();ndis_activation_poll(&a,now/10); }
    assert(a.state==NDIS_ACT_TESTING && mp.state==NDIS_MP_RUNNING && !attempt_marker);
    assert(ndis_activation_probe(&a,now/10));
    uint8_t frame[60]={0};uint32_t token;send_status=NDIS_SUCCESS;
    assert(ndis_channel_send(&channel,frame,60,&token)==1);tick();assert(a.tx && !a.rx);
    rx();ndis_activation_poll(&a,now/10);assert(a.state==NDIS_ACT_READY && !attempt_marker);
    assert(ndis_activation_enable(&a,false) && mp.admin_disabled && !attempt_marker);
    assert(ndis_activation_enable(&a,true) && !mp.admin_disabled && !attempt_marker);
    admission=0;
    defer_start=true;mp_setup(false);defer_start=false;fail_initialize=true;a=(struct ndis_activation){0};
    assert(ndis_activation_start(&a,&ops,now/10));
    for(unsigned i=0;i<200 && a.state==NDIS_ACT_STARTING;i++) { tick();ndis_activation_poll(&a,now/10); }
    assert(a.state==NDIS_ACT_FAILED && attempt_marker && mp.state==NDIS_MP_FAILED && !ndis_host_live(&h));
    fail_initialize=false;attempt_marker=false;
    puts("PASS synthetic NDIS functional admission: real DriverEntry/Initialize/OIDs, completed TX and copied RX, Disable/Enable filter OIDs, failed initialize fenced");
}
static void legacy_registration(void)
{
    for(unsigned version=3;version<=5;version++) {
        defer_start=true;mp_setup(false);defer_start=false;
        chars.major=(uint8_t)version;chars.minor=0;chars.pnp=chars.shutdown=0;
        chars_bytes=version==3?60:version==4?72:96;
        if(version==3) { chars.send=chars.send_packets;chars.send_packets=chars.return_packet=0; }
        /* Poison the absent suffix: the host must never read or publish it. */
        memset((uint8_t *)&chars+chars_bytes,0xa5,sizeof(chars)-chars_bytes);
        assert(ndis_mp_start(&mp,0x20d000,0x20d100));until_running();
        assert(mp.chars.major==version && !mp.chars.minor && mp.attributes_set && mp.serialized);
        for(unsigned i=chars_bytes;i<sizeof(mp.chars);i++) assert(!((uint8_t *)&mp.chars)[i]);
        uint8_t frame[60]={2};frame[12]=8;uint32_t token;
        send_status=NDIS_SUCCESS;
        assert(ndis_channel_send(&channel,frame,sizeof(frame),&token)==1);tick();assert(completed==1);
        send_status=NDIS_PENDING;
        assert(ndis_channel_send(&channel,frame,sizeof(frame),&token)==1);tick();
        assert(completed==1 && mp.tx[1].live);
        assert(ndis_mp_send_complete(&mp,mp.tx[1].packet,NDIS_SUCCESS));tick();assert(completed==2);
        if(version==3) {
            uint32_t header=ndis_nt_pool(&r,0,14,1),look=ndis_nt_pool(&r,0,46,1);
            assert(wr(0,header,frame,14) && wr(0,look,frame+14,46));
            uint32_t indication[8]={mp.adapter,123,header,header,14,look,46,46};
            assert(!svc(NDIS_OP_EthFilterDprIndicateReceive,indication,8));
            assert(!svc(NDIS_OP_EthFilterDprIndicateReceiveComplete,indication,1));
            uint8_t copied[NDIS_RING_FRAME];unsigned bytes;
            assert(ndis_channel_receive(&channel,copied,&bytes)==1 && bytes==60 && !memcmp(copied,frame,60));
            /* The exported alias must park and resume the same nested
             * TransferData continuation as the macro-reached slot. */
            uint32_t active;assert(mp_queue(0,NDIS_HOST_DPC,0x100000+DPC,0,0,&active));
            struct ndis_host_event event;assert(ndis_host_take(&h,now/10,&event));
            indication[6]=4;
            assert(!svc(NDIS_OP_EthFilterDprIndicateReceive,indication,8));
            struct trap_frame tf={.cs=0x1b,.eip=0x100050,.eflags=0x202,.user_esp=0x20c000};
            assert(ndis_mp_park(&mp,&tf) && ndis_mp_resume(&mp,&tf)==-1);
            assert(run_callback() && ndis_mp_resume(&mp,&tf)==1 && transferred==1);tick();
            assert(!mp.transfer.live && ndis_host_complete(&h,7,active,now/10));
            assert(ndis_channel_receive(&channel,copied,&bytes)==1 && bytes==60);
            assert(!memcmp(copied,frame,14));
            for(unsigned j=14;j<60;j++) assert(copied[j]==0x5a);
        } else rx();
        assert(ndis_mp_reset(&mp));tick();until_running();
        uint32_t shutdown[3]={mp.adapter,mp.context,0x100000+SHUTDOWN};
        assert(!svc(NDIS_OP_NdisMRegisterAdapterShutdownHandler,shutdown,3));
        assert(ndis_mp_shutdown(&mp));tick();assert(mp.state==NDIS_MP_STOPPED && !mp.halted && mp.driver_object==0x20d000); /* round 25: no unload at shutdown */
    }
    /* Wrong versions, wrong record sizes and non-executable callback addresses
     * never publish a registration. */
    for(unsigned bad=0;bad<10;bad++) {
        defer_start=true;mp_setup(false);defer_start=false;mp.state=NDIS_MP_ENTRY;
        unsigned bytes=60;chars.major=3;chars.minor=0;chars.send=chars.send_packets;
        if(bad==0) chars.major=2;
        if(bad==1) chars.minor=1;
        if(bad==2) bytes=59;
        if(bad==3) bytes=sizeof(chars)+1;
        if(bad==4) chars.initialize=0;
        if(bad==5) chars.transfer=0;
        if(bad==6) chars.send=0;
        if(bad==7) chars.initialize=0x200000;
        if(bad==8) { chars.major=4;bytes=72;chars.allocate_complete=0x200000; }
        if(bad==9) chars.reserved=1;
        uint32_t at=ndis_nt_pool(&r,0,sizeof(chars),1);assert(wr(0,at,&chars,sizeof(chars)));
        assert(ndis_mp_register(&mp,at,bytes)!=NDIS_SUCCESS && mp.state==NDIS_MP_ENTRY);
    }
    /* Every callback slot in both historical layouts is checked. */
    for(unsigned version=3;version<=4;version++) for(unsigned off=8;off<(version==3?60u:72u);off+=4) {
        defer_start=true;mp_setup(false);defer_start=false;mp.state=NDIS_MP_ENTRY;
        chars.major=(uint8_t)version;chars.minor=0;chars.send=0x100000+SEND;
        pe_put32((uint8_t *)&chars+off,0x200000);
        uint32_t at=ndis_nt_pool(&r,0,sizeof(chars),1);assert(wr(0,at,&chars,sizeof(chars)));
        assert(ndis_mp_register(&mp,at,version==3?60:72)!=NDIS_SUCCESS && mp.state==NDIS_MP_ENTRY);
    }
    for(unsigned version=3;version<=4;version++) for(unsigned larger=0;larger<2;larger++) {
        defer_start=true;mp_setup(false);defer_start=false;mp.state=NDIS_MP_ENTRY;
        chars.major=(uint8_t)version;chars.minor=0;chars.send=0x100000+SEND;
        unsigned minimum=version==3?60:72;
        memset((uint8_t *)&chars+minimum,0xa5,sizeof(chars)-minimum);
        uint32_t at=larger?0x20d000:0x210000-minimum;
        assert(wr(0,at,&chars,larger?sizeof(chars):minimum));
        assert(ndis_mp_register(&mp,at,larger?sizeof(chars):minimum)==NDIS_SUCCESS);
        for(unsigned i=minimum;i<sizeof(mp.chars);i++) assert(!((uint8_t *)&mp.chars)[i]);
    }
    mp_setup(false);
    const struct { const char *name;unsigned words; } old[]={
        {"NdisMSetAttributes",4},{"NdisAllocateMemory",5},{"NdisQueryBuffer",3}};
    size_t count;const struct ndis_export *exports=ndis_exports(&count);
    for(unsigned i=0;i<3;i++) {
        const struct ndis_export *e=ndis_export_find(exports,count,"ndis.sys",old[i].name,0);
        assert(e && e->implemented && e->stack_bytes==old[i].words*4 && e->abi==NDIS_ABI_STDCALL);
    }
    uint32_t allocate[5]={mp.scratch,64,0,UINT32_MAX,UINT32_MAX},address;
    assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_SUCCESS && rd(0,mp.scratch,&address,4) && address);
    uint32_t mdl=ndis_nt_mdl(&r,address,64),query[3]={mdl,mp.scratch+4,mp.scratch+8},result[2];
    assert(mdl && !svc(NDIS_OP_NdisQueryBuffer,query,3) && rd(0,mp.scratch+4,result,8));
    assert(result[0]==address && result[1]==64);
    assert(ndis_nt_free_mdl(&r,mdl));
    uint32_t release[3]={address,64,0};assert(!svc(NDIS_OP_NdisFreeMemory,release,3));
    /* Round 21 (decision 2, ReactOS memory.c): CONTIGUOUS (1), NONCACHED (2) and both are served write-back
     * from physically contiguous pool runs below HighestAcceptableAddress; unknown bits fail. */
    for(unsigned flags=1;flags<=3;flags++) {
        allocate[2]=flags;assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_SUCCESS);
        uint32_t physical;assert(rd(0,mp.scratch,&address,4) && address && ndis_nt_pool_physical(&r,address,64,&physical,NULL));
        uint32_t freed[3]={address,64,flags};assert(!svc(NDIS_OP_NdisFreeMemory,freed,3));
    }
    allocate[2]=4;assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_FAILURE);
    assert(rd(0,mp.scratch,&address,4) && !address && mp.state==NDIS_MP_RUNNING);
    unsigned held=live_allocations();
    allocate[2]=1;allocate[3]=0;allocate[4]=0;                                   /* nothing at or below physical 0 */
    assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_FAILURE && rd(0,mp.scratch,&address,4) && !address);
    allocate[2]=0;assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_FAILURE && live_allocations()==held);
    allocate[3]=UINT32_MAX;allocate[4]=0;                                        /* the 4 GiB bound: served */
    assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_SUCCESS && rd(0,mp.scratch,&address,4) && address);
    uint32_t freed[3]={address,64,0};assert(!svc(NDIS_OP_NdisFreeMemory,freed,3) && live_allocations()==held);
    allocate[1]=0;assert(svc(NDIS_OP_NdisAllocateMemory,allocate,5)==NDIS_FAILURE);
    struct ndis_nt_string left={6,6,mp.scratch+32},right={6,6,mp.scratch+40};
    const uint16_t lower[3]={'a',0,0xe9},upper[3]={'A',0,0xc9};
    assert(wr(0,mp.scratch,&left,8) && wr(0,mp.scratch+8,&right,8) &&
           wr(0,left.buffer,lower,6) && wr(0,right.buffer,upper,6));
    uint32_t compare[3]={mp.scratch,mp.scratch+8,0};
    assert(!svc(NDIS_OP_NdisEqualString,compare,3));
    compare[2]=1;assert(svc(NDIS_OP_NdisEqualString,compare,3)==1);
    compare[2]=0x100;assert(!svc(NDIS_OP_NdisEqualString,compare,3)); /* BOOLEAN is low byte */
    puts("PASS synthetic NT NDIS 3/4/5 versioned registration, Send/TransferData/packet TX/RX, reset/shutdown, legacy services and hostile callbacks");
}
/* fx-ndis round 20: NdisWriteConfiguration through a model of the kernel
 * store (native_ndis.c), and REG_SZ values read as integers. */
static struct { char key[148],name[132];uint32_t type,bytes;uint8_t *data;bool live; } written[8];   /* round 33: NDIS_CONFIG_KEY */
static uint32_t written_count;
static uint32_t test_config_write(void *ctx,const char *key,const char *name,uint32_t type,uint32_t bytes,
                                  int (*fill)(void *,uint8_t *,uint32_t),void *fill_context)
{
    (void)ctx;unsigned slot=8;
    for(unsigned i=0;i<8;i++) if(written[i].live && ciuki_ndis_ansi_compare(written[i].key,key,0) &&
        ciuki_ndis_ansi_compare(written[i].name,name,0)) { slot=i;break; }
    if(slot==8) for(unsigned i=0;i<8;i++) if(!written[i].live) { slot=i;break; }
    if(slot==8) return NDIS_RESOURCES;
    uint8_t *data=malloc(bytes?bytes:1);assert(data);
    if(!fill(fill_context,data,bytes) || !ndp_value_valid(type,data,bytes)) { free(data);return NDIS_FAILURE; }
    if(written[slot].live) free(written[slot].data);
    strcpy(written[slot].key,key);strcpy(written[slot].name,name);
    written[slot].type=type;written[slot].bytes=bytes;written[slot].data=data;written[slot].live=true;written_count++;
    return NDIS_SUCCESS;
}
static int test_config_value(void *ctx,unsigned index,struct ndp_value_view *out)
{
    (void)ctx;
    for(unsigned i=0;i<8;i++) if(written[i].live && !index--) {
        *out=(struct ndp_value_view){written[i].key,written[i].name,written[i].type,written[i].bytes,written[i].data};return 1;
    }
    return 0;
}
static void written_reset(void)
{ for(unsigned i=0;i<8;i++) { if(written[i].live) free(written[i].data);written[i].live=false; }written_count=0; }
/* NdisWriteConfiguration(&status, handle, keyword, parameter). */
static uint32_t config_write_call(uint32_t buf,uint32_t handle,const char *name,uint32_t type,uint32_t word,
                                  const void *data,unsigned bytes)
{
    config_name(buf,name);
    uint32_t parameter[3]={type,word,buf+128};
    if(data) assert(wr(0,buf+128,data,bytes));
    uint32_t a[4]={buf,handle,buf+16,buf+96},status=0x12345678;
    assert(wr(0,buf+96,parameter,12) && wr(0,buf,&status,4) && !svc(NDIS_OP_NdisWriteConfiguration,a,4));
    return config_status(buf);
}
static uint32_t config_read_as(uint32_t buf,uint32_t handle,const char *text,uint32_t requested,uint32_t *value)
{
    config_name(buf,text);uint32_t a[5]={buf,buf+4,handle,buf+16,requested},at=0;
    assert(!svc(NDIS_OP_NdisReadConfiguration,a,5));
    if(config_status(buf)!=NDIS_SUCCESS) return config_status(buf);
    assert(rd(0,buf+4,&at,4) && rd(0,at,value,12));
    return NDIS_SUCCESS;
}
static void configuration_writes(void)
{
    mp_setup(false);written_reset();memset(&configuration,0,sizeof(configuration));configuration.version=7;ns.parameters=CONFIG;
    const char *names[]={"Duplex","Decimal","Hexa","Prefixed","Empty","Spaced","Mixed"};
    const char *values[]={"0","10","1f","0x10","","1 0","12AB"};
    configuration.parameter_count=7;
    for(unsigned i=0;i<7;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,"adapter/");strcpy(p->name,names[i]);
        p->type=NDP_STRING;p->bytes=(uint32_t)strlen(values[i])+1;strcpy((char *)p->data,values[i]);
    }
    strcpy(ndp_parameter_mut(&configuration,6)->key,"adapter/Caf\351\\Child");
    uint32_t buf=ndis_nt_pool(&r,0,512,1),root=config_root(buf),v[3];assert(buf);
    /* Reading REG_SZ as integers (ReactOS IsValidNumericString/RtlUnicodeStringToInteger). */
    assert(config_read_as(buf,root,"decimal",0,v)==NDIS_SUCCESS && v[0]==0 && v[1]==10);
    assert(config_read_as(buf,root,"DECIMAL",1,v)==NDIS_SUCCESS && v[0]==0 && v[1]==16);
    assert(config_read_as(buf,root,"Hexa",1,v)==NDIS_SUCCESS && v[0]==0 && v[1]==0x1f);
    assert(config_read_as(buf,root,"Hexa",0,v)==NDIS_SUCCESS && v[0]==2);          /* not decimal: the string */
    assert(config_read_as(buf,root,"Decimal",2,v)==NDIS_SUCCESS && v[0]==2 && v[1]==(4u|4u<<16));
    assert(config_read_as(buf,root,"Prefixed",1,v)==NDIS_SUCCESS && v[0]==2);      /* 'x' is no hex digit */
    assert(config_read_as(buf,root,"Empty",0,v)==NDIS_SUCCESS && v[0]==2);
    assert(config_read_as(buf,root,"Spaced",0,v)==NDIS_SUCCESS && v[0]==2);
    assert(config_read_as(buf,root,"Duplex",0,v)==NDIS_SUCCESS && v[0]==0 && v[1]==0);
    /* No store bound: NDIS_STATUS_RESOURCES, nothing written. */
    assert(config_write_call(buf,root,"Duplex",0,2,0,0)==NDIS_RESOURCES);
    ns.ops.config_write=test_config_write;ns.ops.config_value=test_config_value;
    /* Integer and HexInteger as REG_SZ text; read back as integers. */
    assert(config_write_call(buf,root,"duplex",0,2,0,0)==NDIS_SUCCESS && written[0].type==NDP_STRING &&
           !strcmp((char *)written[0].data,"2") && !strcmp(written[0].key,"adapter/") && !strcmp(written[0].name,"duplex"));
    assert(config_read_as(buf,root,"DUPLEX",0,v)==NDIS_SUCCESS && v[0]==0 && v[1]==2);
    assert(config_write_call(buf,root,"Duplex",0,4000000000u,0,0)==NDIS_SUCCESS && written_count==2 &&
           !strcmp((char *)written[0].data,"4000000000"));                          /* replaced, case-insensitive */
    assert(config_write_call(buf,root,"Mask",1,0xbeef,0,0)==NDIS_SUCCESS && !strcmp((char *)written[1].data,"BEEF"));
    assert(config_read_as(buf,root,"mask",1,v)==NDIS_SUCCESS && v[0]==0 && v[1]==0xbeef);
    assert(config_read_as(buf,root,"mask",0,v)==NDIS_SUCCESS && v[0]==2);
    assert(config_write_call(buf,root,"Zero",1,0,0,0)==NDIS_SUCCESS && !strcmp((char *)written[2].data,"0"));
    /* String: the counted text plus a terminator, in the system code page. */
    const uint16_t cafe[4]={'C','a','f',0xe9};
    assert(config_write_call(buf,root,"Name",2,8|8u<<16,cafe,8)==NDIS_SUCCESS && written[3].bytes==5 &&
           !memcmp(written[3].data,"Caf\351",5));
    assert(config_read_as(buf,root,"name",2,v)==NDIS_SUCCESS && v[0]==2 && v[1]==(8u|8u<<16));
    uint16_t back[4];assert(rd(0,v[2],back,8) && !memcmp(back,cafe,8));
    const uint16_t outside[2]={'A',0x0100};                                          /* not in Windows-1252 */
    assert(config_write_call(buf,root,"Outside",2,4|4u<<16,outside,4)==NDIS_FAILURE && written_count==5);
    assert(config_write_call(buf,root,"Odd",2,3|4u<<16,outside,4)==NDIS_FAILURE);
    /* MultiString: complete, missing terminators, empty. */
    const uint16_t list[5]={'a',0,'b',0,0};
    assert(config_write_call(buf,root,"List",3,10|10u<<16,list,10)==NDIS_SUCCESS && written[4].type==NDP_MULTI_STRING &&
           written[4].bytes==5 && !memcmp(written[4].data,"a\0b\0",5));
    assert(config_write_call(buf,root,"Short",3,6|6u<<16,list,6)==NDIS_SUCCESS && written[5].bytes==5 &&
           !memcmp(written[5].data,"a\0b\0",5));
    assert(config_write_call(buf,root,"Short",3,4|4u<<16,list,4)==NDIS_SUCCESS && written[5].bytes==3 &&
           !memcmp(written[5].data,"a\0",3));
    assert(config_write_call(buf,root,"None",3,0,list,0)==NDIS_SUCCESS && written[6].bytes==2 && !written[6].data[0]);
    assert(config_read_as(buf,root,"List",0,v)==NDIS_SUCCESS && v[0]==3 && v[1]==(10u|10u<<16));
    const uint16_t hole[4]={'a',0,0,'b'};                                            /* an empty string inside */
    assert(config_write_call(buf,root,"Hole",3,8|8u<<16,hole,8)==NDIS_FAILURE);
    /* Binary: the bytes. */
    const uint8_t blob[3]={9,0,7};
    assert(config_write_call(buf,root,"Blob",4,3,blob,3)==NDIS_SUCCESS && written[7].type==NDP_BINARY && written[7].bytes==3 &&
           !memcmp(written[7].data,blob,3));
    assert(config_read_as(buf,root,"blob",0,v)==NDIS_SUCCESS && v[0]==4 && v[1]==3);
    assert(config_write_call(buf,root,"Full",0,1,0,0)==NDIS_RESOURCES);             /* the store is full */
    assert(config_write_call(buf,root,"Duplex",5,0,0,0)==NDIS_NOT_SUPPORTED);       /* unknown type */
    /* A subkey's value lives under its key; the root keeps the package's. */
    written_reset();
    uint32_t parent=config_child(buf,root,"cAF\311",NDIS_SUCCESS),child=config_child(buf,parent,"Child",NDIS_SUCCESS);
    assert(config_write_call(buf,child,"Duplex",0,7,0,0)==NDIS_SUCCESS && !strcmp(written[0].key,"adapter/Caf\351\\Child"));
    assert(config_read_as(buf,child,"Duplex",0,v)==NDIS_SUCCESS && v[1]==7);
    assert(config_read_as(buf,root,"Duplex",0,v)==NDIS_SUCCESS && v[0]==0 && v[1]==0);
    assert(config_read_as(buf,child,"Mixed",1,v)==NDIS_SUCCESS && v[1]==0x12ab);
    assert(ndis_host_live(&h));
    unsigned faults=0;
    for(unsigned bad=0;bad<4;bad++) {
        mp_setup(false);written_reset();ns.parameters=CONFIG;ns.ops.config_write=test_config_write;ns.ops.config_value=test_config_value;
        buf=ndis_nt_pool(&r,0,512,1);root=config_root(buf);
        uint32_t a[4]={buf,root,buf+16,buf+96};config_name(buf,"X");
        uint32_t parameter[3]={2,8|8u<<16,0xbffffff0};assert(wr(0,buf+96,parameter,12));
        if(bad==0) a[1]=0x1234;                     /* not a configuration handle */
        if(bad==1) h.irql=2;                        /* above PASSIVE_LEVEL */
        if(bad==2) a[3]=0xbffffff8;                 /* unreadable parameter */
        (void)svc(NDIS_OP_NdisWriteConfiguration,a,4); /* bad==3: unreadable string data */
        assert(!ndis_host_live(&h) && written_count==0);faults++;
    }
    written_reset();
    printf("PASS NT NdisWriteConfiguration: integer/hex as REG_SZ, string, multi-string terminators, binary, replace, subkeys, "
           "code-page refusal, store full, unsupported type; REG_SZ read as integers; %u contained faults\n",faults);
}
/* fx-ndis round 20: NdisMGetDeviceProperty, IoBuildSynchronousFsdRequest
 * and IofCallDriver into the PCI PDO model. */
static uint8_t pdo_config[256];static unsigned pdo_reads,pdo_writes;
static unsigned irp_pci(void *ctx,bool write,unsigned offset,void *data,unsigned bytes)
{
    (void)ctx;assert(offset+bytes<=256);
    if(write) { memcpy(pdo_config+offset,data,bytes);pdo_writes++; } else { memcpy(data,pdo_config+offset,bytes);pdo_reads++; }
    return offset+bytes>0x40?0x40-offset:bytes;                       /* a device with a 64-byte header only */
}
static unsigned irp_resources(void *ctx,void *data,unsigned n)
{
    (void)ctx;uint8_t list[40]={1,0,1,0,2,0,0,0, 1,1,1,0,0,0x30,0,0,0,0,0,0,0x20,0,0,0, 2,3,0,0,11,0,0,0,11,0,0,0,1,0,0,0};
    assert(n>=sizeof(list));memcpy(data,list,sizeof(list));return sizeof(list);
}
static uint64_t nt_op(unsigned op,const uint32_t *args,unsigned count)
{ memcpy(memory+0xe800,args,count*4);return ndis_nt_service(&services,op,0x20e800); }
#define OP_KE_INITIALIZE_EVENT 31u
#define OP_IO_BUILD 100u
/* fx-ndis round 22: IofCallDriver is the completion loop's phase 0
 * (operation 143: phase, DeviceObject, Irp; a routine call goes to the
 * argument block +12). */
#define OP_IRP_CALL 143u
#define OP_IRP_COMPLETE 146u
static uint64_t call_driver(const uint32_t *c)
{ uint32_t a[3]={0,c[0],c[1]};return nt_op(OP_IRP_CALL,a,3); }
static uint32_t irp_build(uint32_t device,uint32_t major,uint32_t event,uint32_t iosb)
{
    uint32_t a[7]={major,device,0,0,0,event,iosb};
    return (uint32_t)nt_op(OP_IO_BUILD,a,7);
}
static void irp_next(uint32_t irp,uint8_t minor,uint32_t p1,uint32_t p2,uint32_t p3,uint32_t p4,uint8_t control,uint32_t routine)
{
    uint32_t current;assert(rd(0,irp+0x60,&current,4));uint32_t at=current-0x24;
    uint8_t stack[0x24];assert(rd(0,at,stack,0x24));
    stack[1]=minor;stack[3]=control;pe_put32(stack+4,p1);pe_put32(stack+8,p2);pe_put32(stack+0xc,p3);pe_put32(stack+0x10,p4);
    pe_put32(stack+0x1c,routine);assert(wr(0,at,stack,0x24));
}
static void irp_services(void)
{
    mp_setup(false);ns.ops.resources=irp_resources;ns.bus_number=2;
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.pci=irp_pci};
    for(unsigned i=0;i<256;i++) pdo_config[i]=(uint8_t)i;
    uint32_t out=ndis_nt_pool(&r,0,64,1);assert(out);
    /* NdisMGetDeviceProperty: every output, then only some (NULL skipped). */
    uint32_t a[6]={mp.adapter,out,out+4,out+8,out+12,out+16},v[5];
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,a,6) && rd(0,out,v,20));
    uint32_t pdo=v[0],fdo=v[1];
    assert(pdo && fdo && v[2]==pdo && r.device_pdo==pdo && r.device_fdo==fdo);
    uint8_t object[0xb8];assert(rd(0,pdo,object,0xb8) && pe_u16(object)==3 && pe_u16(object+2)==0xb8 && object[0x30]==1 &&
                                pe_u32(object+0x2c)==4 && pe_u32(object+0x1c)==0x1000 && pe_u32(object+0x10)==fdo);
    assert(rd(0,fdo,object,0xb8) && object[0x30]==2 && pe_u32(object+0x2c)==0x17 && !pe_u32(object+0x10));
    uint8_t list[52];assert(rd(0,v[3],list,52) && pe_u32(list)==1 && pe_u32(list+4)==5 && pe_u32(list+8)==2 &&
                            pe_u32(list+16)==2 && list[20]==1 && pe_u32(list+24)==0x3000 && list[36]==2 && pe_u32(list+40)==11 && pe_u32(list+44)==11);
    assert(rd(0,v[4],list,52) && pe_u32(list+24)==0x3000 && pe_u32(list+40)==16 && pe_u32(list+44)==0x3b); /* IRQL 27-11, vector 0x30+11 */
    uint32_t again[6]={mp.adapter,0,0,out+32,0,0},next;
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,again,6) && rd(0,out+32,&next,4) && next==pdo && rd(0,out,v,4) && v[0]==pdo);
    /* KeInitializeEvent, IoBuildSynchronousFsdRequest(IRP_MJ_PNP, next). */
    uint32_t event=ndis_nt_pool(&r,0,16,2),iosb=ndis_nt_pool(&r,0,8,3),buffer=ndis_nt_pool(&r,0,64,4);
    uint32_t ev[3]={event,0,0};assert(nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);
    uint32_t irp=irp_build(next,0x1b,event,iosb);assert(irp);
    uint8_t head[0x70];assert(rd(0,irp,head,0x70) && pe_u16(head)==6 && pe_u16(head+2)==0x70+0x24 && head[0x22]==1 &&
                              head[0x23]==2 && pe_u32(head+0x28)==iosb && pe_u32(head+0x2c)==event && pe_u32(head+0x60)==irp+0x70+0x24);
    uint8_t stack[0x24];assert(rd(0,irp+0x70,stack,0x24) && stack[0]==0x1b && !stack[1]);
    /* IRP_MN_READ_CONFIG of the vendor/device words. */
    irp_next(irp,0x0f,0,buffer,0,4,0,0);uint32_t preset=0xc00000bbu;assert(wr(0,irp+0x18,&preset,4));
    uint32_t call[2]={next,irp},word,status[2];
    assert(call_driver(call)==0 && pdo_reads==1 && rd(0,buffer,&word,4) && word==0x03020100u);
    assert(rd(0,iosb,status,8) && status[0]==0 && status[1]==4 && r.event[0].count==1);
    assert(!ndis_nt_allocation_at(&r,irp));                               /* the I/O manager freed it */
    /* IRP_MN_WRITE_CONFIG; a read past the 64-byte header: STATUS_UNSUCCESSFUL, Information 0. */
    uint32_t value=0xa5a5a5a5u;assert(wr(0,buffer,&value,4));
    irp=irp_build(next,0x1b,event,iosb);irp_next(irp,0x10,0,buffer,0x3c,4,0,0);call[1]=irp;
    assert(call_driver(call)==0 && pe_u32(pdo_config+0x3c)==0xa5a5a5a5u && pdo_writes==1);
    irp=irp_build(next,0x1b,event,iosb);irp_next(irp,0x0f,0,buffer,0x3e,4,0,0);call[1]=irp;
    assert(call_driver(call)==0xc0000001u && rd(0,iosb,status,8) && status[1]==0);
    irp=irp_build(next,0x1b,event,iosb);irp_next(irp,0x0f,1,buffer,0,4,0,0);call[1]=irp;           /* attribute memory on PCI */
    assert(call_driver(call)==0xc0000001u);
    /* QUERY_INTERFACE for GUID_PCMCIA_INTERFACE_STANDARD (bcmwl5.sys): the PCI PDO does not know it. */
    static const uint8_t pcmcia[16]={0xdf,0xda,0xd5,0xbe,0xfb,0x38,0xd1,0x11,0x94,0x62,0x00,0xc0,0x4f,0xb9,0x60,0xee};
    uint32_t guid=ndis_nt_pool(&r,0,16,5),iface=ndis_nt_pool(&r,0,28,6);assert(wr(0,guid,pcmcia,16));
    irp=irp_build(next,0x1b,event,iosb);irp_next(irp,0x08,guid,0x1c,iface,0,0,0);call[1]=irp;
    assert(wr(0,irp+0x18,&preset,4) && call_driver(call)==0xc00000bbu);
    /* Another minor keeps the sender's status; another major is invalid. */
    uint32_t mine=0xc0000002u;irp=irp_build(next,0x1b,event,iosb);irp_next(irp,0x18,0,0,0,0,0,0);call[1]=irp;
    assert(wr(0,irp+0x18,&mine,4) && call_driver(call)==0xc0000002u);
    uint32_t offset=ndis_nt_pool(&r,0,8,7);uint32_t start[2]={0x200,0};assert(wr(0,offset,start,8));
    uint32_t read[7]={3,next,buffer,16,offset,event,iosb};irp=(uint32_t)nt_op(OP_IO_BUILD,read,7);
    assert(irp && rd(0,irp,head,0x70) && pe_u32(head+0x3c)==buffer && rd(0,irp+0x70,stack,0x24) && stack[0]==3 &&
           pe_u32(stack+4)==16 && pe_u32(stack+0xc)==0x200);
    call[1]=irp;assert(call_driver(call)==0xc0000010u);
    assert(ndis_host_live(&h));
    unsigned faults=0;
    for(unsigned bad=0;bad<6;bad++) {
        mp_setup(false);services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.pci=irp_pci};
        out=ndis_nt_pool(&r,0,64,1);uint32_t g[6]={mp.adapter,out,out+4,out+8,0,0};
        assert(!svc(NDIS_OP_NdisMGetDeviceProperty,g,6) && rd(0,out,v,12));
        event=ndis_nt_pool(&r,0,16,2);iosb=ndis_nt_pool(&r,0,8,3);ev[0]=event;assert(nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);
        irp=irp_build(v[2],0x1b,event,iosb);assert(irp);irp_next(irp,0x0f,0,ndis_nt_pool(&r,0,8,4),0,4,0,0);
        uint32_t c[2]={v[2],irp};
        if(bad==0) c[0]=v[1];                                     /* the FDO is NDIS's, not a target */
        if(bad==1) c[1]=out;                                      /* not an IRP this host built */
        if(bad==2) irp_next(irp,0x0f,0,out,0,4,0xe0,0);           /* a completion routine at NULL (round 22) */
        if(bad==3) { assert(call_driver(c)==0);ndis_nt_pool(&r,0,8,9); } /* the IRP is gone after completion */
        if(bad==4) { uint8_t two=1;assert(wr(0,irp+0x23,&two,1)); } /* no stack location left */
        if(bad==5) { uint32_t b[7]={0x1b,out,0,0,0,event,iosb};(void)nt_op(OP_IO_BUILD,b,7); } /* not a DEVICE_OBJECT */
        else (void)call_driver(c);
        assert(!ndis_host_live(&h));faults++;
    }
    printf("PASS NT round 20 WDM IRP path: NdisMGetDeviceProperty objects and raw/translated resources, "
           "IoBuildSynchronousFsdRequest layout, PCI PDO READ/WRITE_CONFIG, QUERY_INTERFACE, preserved status, "
           "invalid major, completion (IoStatusBlock, event, free); %u contained faults\n",faults);
}
/* fx-ndis round 20: PC Card attribute memory through the fx-cardbus hook. */
static uint8_t card_attribute[64];
static unsigned card_access_calls;
static unsigned card_access(void *ctx,bool write,uint32_t offset,void *data,unsigned bytes)
{
    (void)ctx;card_access_calls++;if(offset>=sizeof(card_attribute)) return 0;
    unsigned n=bytes>sizeof(card_attribute)-offset?(unsigned)sizeof(card_attribute)-offset:bytes;
    if(write) memcpy(card_attribute+offset,data,n);else memcpy(data,card_attribute+offset,n);
    return n;
}
static void attribute_services(void)
{
    mp_setup(false);uint32_t buf=ndis_nt_pool(&r,0,512,1);assert(buf);
    for(unsigned i=0;i<sizeof(card_attribute);i++) card_attribute[i]=(uint8_t)(0x80+i);
    uint32_t a[4]={mp.adapter,0,buf,16};
    assert(svc(NDIS_OP_NdisReadPcmciaAttributeMemory,a,4)==0 && svc(NDIS_OP_NdisWritePcmciaAttributeMemory,a,4)==0); /* not a PC Card */
    ns.ops.attribute=card_access;
    uint8_t got[300];
    assert(svc(NDIS_OP_NdisReadPcmciaAttributeMemory,a,4)==16 && rd(0,buf,got,16) && got[0]==0x80 && got[15]==0x8f);
    a[1]=32;a[3]=300;assert(svc(NDIS_OP_NdisReadPcmciaAttributeMemory,a,4)==32 && rd(0,buf,got,32) && got[31]==0xbf); /* the end */
    uint8_t cor[2]={0x41,0x00};assert(wr(0,buf,cor,2));a[1]=0x3e;a[3]=2;
    assert(svc(NDIS_OP_NdisWritePcmciaAttributeMemory,a,4)==2 && card_attribute[0x3e]==0x41 && !card_attribute[0x3f]);
    a[3]=0;assert(svc(NDIS_OP_NdisReadPcmciaAttributeMemory,a,4)==0);
    assert(ndis_host_live(&h));
    a[0]=mp.adapter+4;a[3]=4;(void)svc(NDIS_OP_NdisReadPcmciaAttributeMemory,a,4);assert(!ndis_host_live(&h)); /* foreign handle */
    const uint32_t bad[3]={0xbffffff0u,0xfffffff0u,0x1000u};
    for(unsigned i=0;i<3;i++) {
        mp_setup(false);ns.ops.attribute=card_access;uint32_t b[4]={mp.adapter,0,bad[i],64};
        card_access_calls=0;(void)svc(NDIS_OP_NdisReadPcmciaAttributeMemory,b,4);
        assert(!ndis_host_live(&h) && !card_access_calls); /* invalid/wrapped span before bus access */
    }
    puts("PASS NDIS round 20 PC Card attribute memory: no socket transfers nothing, socket reads/writes with short ends, four contained faults before bus access");
}
/* fx-ndis round 20: ZwOpenKey/ZwQueryValueKey on the service view. */
#define OP_ZW_CLOSE 16u
#define OP_ZW_OPEN_KEY 102u
#define OP_ZW_QUERY_VALUE_KEY 103u
static uint32_t reg_open(uint32_t buf,uint32_t root,const char *path,uint32_t *handle)
{
    uint8_t unicode[400];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),path,strlen(path),unicode,sizeof(unicode),&produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+64};
    uint32_t attrs[6]={24,root,buf+40,0x240,0,0};
    assert(wr(0,buf+40,&name,8) && wr(0,buf+64,unicode,(unsigned)produced) && wr(0,buf+8,attrs,24));
    uint32_t a[3]={buf,0x20019,buf+8};uint32_t status=(uint32_t)nt_op(OP_ZW_OPEN_KEY,a,3);
    assert(rd(0,buf,handle,4));return status;
}
static uint32_t reg_query(uint32_t buf,uint32_t key,const char *value,uint32_t class,uint32_t length,uint32_t *result)
{
    uint8_t unicode[128];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),value,strlen(value),unicode,sizeof(unicode),&produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+600};
    assert(wr(0,buf+592,&name,8) && wr(0,buf+600,unicode,(unsigned)produced));
    uint8_t fill[256];memset(fill,0xcc,sizeof(fill));assert(wr(0,buf+700,fill,sizeof(fill)));
    uint32_t a[6]={key,buf+592,class,buf+700,length,buf+4};uint32_t status=(uint32_t)nt_op(OP_ZW_QUERY_VALUE_KEY,a,6);
    assert(rd(0,buf+4,result,4));return status;
}
static void registry_services(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;
    const char *keys[]={"service/","service/","service/Parameters","service/Parameters\\Deep","adapter/","service/Caf\351"};
    const char *names[]={"MaxDevices","Text","Speed","List","MaxDevices","Bin"};
    configuration.parameter_count=6;
    for(unsigned i=0;i<6;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,keys[i]);strcpy(p->name,names[i]);
        p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)(8+i);
    }
    struct ndp_parameter *t=ndp_parameter_mut(&configuration,1);t->type=NDP_STRING;t->bytes=5;memcpy(t->data,"Caf\351",5);
    t=ndp_parameter_mut(&configuration,3);t->type=NDP_MULTI_STRING;t->bytes=5;memcpy(t->data,"a\0b\0",5);
    t=ndp_parameter_mut(&configuration,5);t->type=NDP_BINARY;t->bytes=3;memcpy(t->data,"\1\2\3",3);
    ns.parameters=CONFIG;config_sync();strcpy(config_record->service,"E1000");
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.parameters=config_record};
    uint32_t buf=ndis_nt_pool(&r,0,1024,1),root,key,deep,result,v[16];assert(buf);
    /* The service key by its absolute name (any case), then below it. */
    assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\e1000",&root)==0 && root);
    assert(reg_open(buf,0,"\\REGISTRY\\MACHINE\\SYSTEM\\CURRENTCONTROLSET\\SERVICES\\E1000\\Parameters",&key)==0 && key && key!=root);
    assert(reg_open(buf,key,"deep",&deep)==0 && deep);
    assert(reg_open(buf,root,"caf\311",&v[0])==0);
    uint32_t missing=0x1234;
    const char *absent[]={"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000X",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Other","\\Registry\\Machine\\Software",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000\\Nope",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000\\Parameters\\..",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000\\","\\Registry\\Machine\\System\\CurrentControlSet\\Services"};
    for(unsigned i=0;i<sizeof(absent)/sizeof(absent[0]);i++) assert(reg_open(buf,0,absent[i],&missing)==0xc0000034u && !missing);
    assert(reg_open(buf,root,"Para",&missing)==0xc0000034u);                 /* a prefix is no key */
    {   /* A name outside the system code page names no key, even relative. */
        uint16_t outside[1]={0x0100};struct ndis_nt_string n={2,2,buf+64};uint32_t attrs[6]={24,root,buf+40,0x240,0,0};
        assert(wr(0,buf+40,&n,8) && wr(0,buf+64,outside,2) && wr(0,buf+8,attrs,24));
        uint32_t o[3]={buf,0x20019,buf+8};assert(nt_op(OP_ZW_OPEN_KEY,o,3)==0xc0000034u && rd(0,buf,&missing,4) && !missing);
    }
    assert(reg_open(buf,0x7777,"Parameters",&missing)==0xc0000008u);         /* not a key handle */
    /* KeyValuePartialInformation (e1e5032.sys reads MaxDevices this way with class 1, Full). */
    assert(reg_query(buf,root,"maxdevices",2,64,&result)==0 && result==16 && rd(0,buf+700,v,16) && !v[0] && v[1]==4 && v[2]==4 && v[3]==8);
    assert(reg_query(buf,root,"MaxDevices",1,64,&result)==0 && result==20+20+4 && rd(0,buf+700,v,44) &&
           v[1]==4 && v[2]==40 && v[3]==4 && v[4]==20 && v[10]==8);           /* name "MaxDevices", data at 40 */
    uint16_t name16[10];assert(rd(0,buf+720,name16,20) && name16[0]=='M' && name16[9]=='s');
    assert(reg_query(buf,root,"MaxDevices",3,64,&result)==0 && result==44 && rd(0,buf+700,v,12) && v[2]==40);   /* 40 is 8-aligned */
    assert(reg_query(buf,root,"MaxDevices",4,64,&result)==0 && result==12 && rd(0,buf+700,v,12) && v[0]==4 && v[1]==4 && v[2]==8);
    assert(reg_query(buf,root,"MaxDevices",0,64,&result)==0 && result==32 && rd(0,buf+700,v,12) && v[1]==4 && v[2]==20);
    /* Strings in UTF-16 with their terminators. */
    assert(reg_query(buf,root,"Text",2,64,&result)==0 && result==12+10 && rd(0,buf+700,v,12) && v[1]==1 && v[2]==10);
    uint16_t text16[5];assert(rd(0,buf+712,text16,10) && text16[0]=='C' && text16[3]==0xe9 && !text16[4]);
    assert(reg_query(buf,deep,"List",2,64,&result)==0 && rd(0,buf+700,v,12) && v[1]==7 && v[2]==10);
    uint32_t cafe;assert(reg_open(buf,root,"Caf\351",&cafe)==0 && reg_query(buf,cafe,"bin",2,64,&result)==0 && result==15);
    {   /* fx-ndis round 32 (agent G): key objects for ObReferenceObjectByHandle (CM_KEY_BODY, ReactOS 0.4.15 cm.h),
         * one reference per call, the handle's access; CmKeyObjectType is not exported (no pack driver imports it):
         * any type pointer is another type; the body outlives ZwClose while referenced. */
        const unsigned ob=117u,deref=46u;
        uint32_t out=ndis_nt_pool(&r,0,16,11),object=0,again=0,info[2],body[6];
        uint32_t ref[6]={cafe,0x20019,0,0,out,out+4};
        assert(nt_op(ob,ref,6)==0 && rd(0,out,&object,4) && object && rd(0,out+4,info,8) && !info[0] && info[1]==0x20019);
        assert(rd(0,object,body,24) && body[0]==0x6b793032u && !body[1] && !body[2] && body[3]==4 &&
               body[4]==object+16 && body[5]==object+16);
        assert(nt_op(ob,ref,6)==0 && rd(0,out,&again,4) && again==object);
        ref[2]=0x5ff020;assert(nt_op(ob,ref,6)==0xc0000024u && rd(0,out,&again,4) && !again);   /* not its type */
        ref[2]=0;
        assert(nt_op(OP_ZW_CLOSE,&cafe,1)==0 && ndis_nt_allocation_at(&r,object));            /* still referenced */
        assert(nt_op(ob,ref,6)==0xc0000008u);                                                  /* the handle is gone */
        assert(nt_op(deref,&object,1)==1 && ndis_nt_allocation_at(&r,object));
        assert(nt_op(deref,&object,1)==0 && !ndis_nt_allocation_at(&r,object));               /* the last reference */
        /* Not referenced when its handle closes: the body goes with the handle. */
        assert(reg_open(buf,root,"Caf\351",&cafe)==0);ref[0]=cafe;
        assert(nt_op(ob,ref,6)==0 && rd(0,out,&object,4) && nt_op(deref,&object,1)==0 && ndis_nt_allocation_at(&r,object));
        assert(nt_op(OP_ZW_CLOSE,&cafe,1)==0 && !ndis_nt_allocation_at(&r,object));
        assert(reg_open(buf,root,"Caf\351",&cafe)==0);
        puts("PASS round 32 key objects: ObReferenceObjectByHandle on a registry key handle, its type, ZwClose and the last reference");
    }
    /* Buffer rules: below the fixed part, then cut data. */
    assert(reg_query(buf,root,"Text",2,11,&result)==0xc0000023u && result==22 && rd(0,buf+700,v,4) && v[0]==0xccccccccu);
    assert(reg_query(buf,root,"Text",2,16,&result)==0x80000005u && result==22 && rd(0,buf+700,v,12) && v[2]==10 &&
           rd(0,buf+716,v,4) && v[0]==0xccccccccu);
    assert(reg_query(buf,root,"MaxDevices",1,24,&result)==0x80000005u && result==44 && rd(0,buf+700,v,24) && v[4]==20);
    /* Names: absent value, adapter values are not the service's, another key's value. */
    assert(reg_query(buf,root,"Speed",2,64,&result)==0xc0000034u && reg_query(buf,key,"Speed",2,64,&result)==0);
    assert(reg_query(buf,key,"MaxDevices",2,64,&result)==0xc0000034u && reg_query(buf,root,"Nope",2,64,&result)==0xc0000034u);
    assert(reg_query(buf,root,"MaxDevices",5,64,&result)==0xc000000du);
    uint32_t args[6]={0x7777,buf+592,2,buf+700,64,buf+4};assert(nt_op(OP_ZW_QUERY_VALUE_KEY,args,6)==0xc0000008u);
    /* ZwClose releases the handles. */
    assert(nt_op(OP_ZW_CLOSE,&deep,1)==0 && nt_op(OP_ZW_CLOSE,&deep,1)==0xc0000008u);
    assert(reg_open(buf,deep,"x",&missing)==0xc0000008u);
    assert(ndis_host_live(&h));
    {   /* fx-ndis round 27: the bus driver's own service key, a second view (its package's "service/" values). */
        static const struct { const char *key,*name;uint32_t value; } bv[]={{"service/","Start",3},{"service/Parameters","BusSpeed",7}};
        size_t total=sizeof(struct ndp_manifest)+2*sizeof(struct ndp_value)+8;
        struct ndp_manifest *bus=calloc(1,total);assert(bus);
        bus->version=NDP_VERSION;bus->size=(uint32_t)total;bus->parameter_count=2;bus->tail.value_pool=8;strcpy(bus->service,"nvnetbus");
        struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(bus);uint8_t *data=(uint8_t *)(values+2);
        for(unsigned i=0;i<2;i++) { strcpy(values[i].key,bv[i].key);strcpy(values[i].name,bv[i].name);values[i].type=NDP_DWORD;
                                    values[i].bytes=4;values[i].offset=4*i;memcpy(data+4*i,&bv[i].value,4); }
        uint32_t bus_root,bus_key,own;
        assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nvnetbus",&missing)==0xc0000034u);
        services.bus_parameters=bus;
        assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\NVNETBUS",&bus_root)==0 && bus_root);
        assert(reg_query(buf,bus_root,"Start",2,64,&result)==0 && rd(0,buf+700,v,16) && v[3]==3);
        assert(reg_query(buf,bus_root,"MaxDevices",2,64,&result)==0xc0000034u);            /* the miniport's value is not the bus's */
        assert(reg_open(buf,bus_root,"Parameters",&bus_key)==0 && reg_query(buf,bus_key,"BusSpeed",2,64,&result)==0 &&
               rd(0,buf+700,v,16) && v[3]==7);
        assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nvnetbus\\Parameters",&missing)==0 && missing);
        assert(reg_open(buf,bus_root,"Deep",&missing)==0xc0000034u && reg_open(buf,bus_root,"\001",&missing)==0xc0000034u);
        /* The miniport's view is unchanged beside it. */
        assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000",&own)==0 &&
               reg_query(buf,own,"MaxDevices",2,64,&result)==0 && reg_query(buf,own,"Start",2,64,&result)==0xc0000034u);
        services.bus_parameters=0;free(bus);
    }
    unsigned faults=0;
    for(unsigned bad=0;bad<3;bad++) {
        mp_setup(false);services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.parameters=config_record};
        buf=ndis_nt_pool(&r,0,1024,1);assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000",&root)==0);
        if(bad==0) { uint32_t a[3]={buf,0x20019,0xbffffff0};(void)nt_op(OP_ZW_OPEN_KEY,a,3); }       /* attributes */
        if(bad==1) { uint8_t u[20];size_t p,q;struct ndis_nt_string n={20,20,buf+600};                  /* unwritable output */
                     assert(ciuki_ansi_to_utf16(1252,"MaxDevices",10,u,20,&p,&q)==CIUKI_ANSI_OK);
                     assert(wr(0,buf+592,&n,8) && wr(0,buf+600,u,20));
                     uint32_t a[6]={root,buf+592,2,0xbffffff0,64,buf+4};(void)nt_op(OP_ZW_QUERY_VALUE_KEY,a,6); }
        if(bad==2) { h.irql=2;uint32_t a[3]={buf,0x20019,buf+8};(void)nt_op(OP_ZW_OPEN_KEY,a,3); }   /* DISPATCH_LEVEL */
        assert(!ndis_host_live(&h));faults++;
    }
    printf("PASS NT round 20 registry: service key by absolute and relative names, key existence from the view, "
           "Basic/Full/Partial/Align64 classes, UTF-16 strings, BUFFER_TOO_SMALL/OVERFLOW, handles and ZwClose, round 27 bus driver's "
           "own service key; %u contained faults\n",faults);
}
/* fx-ndis round 21: the IRP/PnP-notification group (Novatel nw01ndis/NWU530/
 * NWVNdis.sys), IoGetDeviceProperty (NVIDIA nvefd*.sys) and the error log
 * (Intel ANS), operations 111-122. */
enum { OP_CLEAR=111,OP_ALLOC_IRP,OP_FREE_IRP,OP_CANCEL_IRP,OP_IOCTL,OP_RELATED,OP_OB_HANDLE,OP_PNP_REGISTER,
       OP_PNP_UNREGISTER,OP_DEVICE_PROPERTY,OP_ERRLOG_ALLOC,OP_ERRLOG_WRITE };
static char r21_line[200];static unsigned r21_lines;
/* Round 23: IoCancelIrp is the callback loop at operation 195 (its stdcall argument at frame+56). */
static uint64_t r21_cancel(uint32_t irp) { uint32_t f[15]={0};f[14]=irp;return nt_op(195,f,15); }
static void r21_debug(void *ctx,const char *text) { (void)ctx;snprintf(r21_line,sizeof(r21_line),"%s",text);r21_lines++; }
static struct ndp_manifest *r21_manifest;
static uint32_t r21_pdo,r21_fdo;
static void r21_setup(void)
{
    mp_setup(false);ns.ops.resources=irp_resources;ns.bus_number=0;
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.pci=irp_pci,.debug=r21_debug,
        .parameters=r21_manifest,.file_type=0x5ff020,.pci_bus=0,.pci_slot=3,.pci_function=1};
    memset(pdo_config,0,sizeof(pdo_config));
    const uint8_t header[0x30]={0xec,0x10,0x39,0x81,7,0,0x90,2,0x10,0,0,2};
    memcpy(pdo_config,header,sizeof(header));pe_put16(pdo_config+0x2c,0x10ec);pe_put16(pdo_config+0x2e,0x8139);
    uint32_t out=ndis_nt_pool(&r,0,64,1),a[6]={mp.adapter,out,out+4,0,0,0};
    assert(out && !svc(NDIS_OP_NdisMGetDeviceProperty,a,6) && rd(0,out,&r21_pdo,4) && rd(0,out+4,&r21_fdo,4));
}
static uint32_t r21_property(uint32_t device,uint32_t property,uint32_t length,uint8_t *data,uint32_t *result)
{
    uint32_t buffer=ndis_nt_pool(&r,0,1024,2),size=ndis_nt_pool(&r,0,4,3);
    uint32_t a[5]={device,property,length,buffer,size};uint32_t status=(uint32_t)nt_op(OP_DEVICE_PROPERTY,a,5);
    if(ndis_host_live(&h)) { assert(rd(0,size,result,4));if(!status && data) assert(rd(0,buffer,data,*result)); }
    return status;
}
static int r21_wide_is(const uint8_t *w,const char *text)
{ for(unsigned i=0;;i++) { if(w[2*i]!=(uint8_t)text[i] || w[2*i+1]) return 0;if(!text[i]) return 1; } }
static void round21_nt_services(void)
{
    r21_manifest=calloc(1,sizeof(*r21_manifest));assert(r21_manifest);strcpy(r21_manifest->name,"Realtek RTL8139 Family PCI Fast Ethernet NIC");
    r21_setup();
    /* KeClearEvent. */
    uint32_t event=ndis_nt_pool(&r,0,16,2),iosb=ndis_nt_pool(&r,0,8,3),ev[3]={event,0,0};
    assert(nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);uint32_t set[3]={event,0,0};assert(nt_op(32,set,3)==0 && r.event[0].count==1);
    assert(nt_op(OP_CLEAR,&event,1)==0 && r.event[0].count==0);
    /* IoAllocateIrp: layout; sent to the PDO it completes and stays the driver's; cancel; IoFreeIrp. */
    uint32_t sizes[2]={2,0},none[2]={0,0},nine[2]={9,0};
    assert(!nt_op(OP_ALLOC_IRP,none,2) && !nt_op(OP_ALLOC_IRP,nine,2));
    uint32_t irp=(uint32_t)nt_op(OP_ALLOC_IRP,sizes,2);uint8_t head[0x70];
    assert(irp && rd(0,irp,head,0x70) && pe_u16(head)==6 && pe_u16(head+2)==0x70+2*0x24 && head[0x22]==2 && head[0x23]==3 &&
           pe_u32(head+0x60)==irp+0x70+2*0x24 && !pe_u32(head+0x28));
    uint32_t buffer=ndis_nt_pool(&r,0,64,4);irp_next(irp,0x0f,0,buffer,0,4,0,0);
    uint32_t major=0x1b;assert(wr(0,irp+0x70+0x24,&major,1));
    uint32_t call[2]={r21_pdo,irp},status[2],word;
    assert(call_driver(call)==0 && rd(0,buffer,&word,4) && word==0x813910ecu);
    assert(ndis_nt_allocation_at(&r,irp) && rd(0,irp,head,0x70) && pe_u32(head+0x18)==0 && pe_u32(head+0x1c)==4 &&
           head[0x23]==4 && pe_u32(head+0x60)==irp+0x70+3*0x24);   /* round 22: StackCount+2 after the walk, as ReactOS */
    assert(r21_cancel(irp)==0 && rd(0,irp,head,0x70) && head[0x24]==1);
    unsigned before=live_allocations();
    assert(nt_op(OP_FREE_IRP,&irp,1)==0 && live_allocations()==before-1 && !ndis_nt_allocation_at(&r,irp));
    /* IoBuildDeviceIoControlRequest, METHOD_BUFFERED: the input in a system buffer, the output as UserBuffer. */
    uint32_t in=ndis_nt_pool(&r,0,8,5),outbuf=ndis_nt_pool(&r,0,16,6);assert(wr(0,in,"abcdefgh",8));
    before=live_allocations();
    uint32_t io[9]={0x222000,r21_pdo,in,8,outbuf,16,0,event,iosb};irp=(uint32_t)nt_op(OP_IOCTL,io,9);
    uint8_t stack[0x24],copy[8];
    assert(irp && rd(0,irp,head,0x70) && pe_u32(head+8)==0x70 && pe_u32(head+0x3c)==outbuf && pe_u32(head+0x28)==iosb &&
           pe_u32(head+0x2c)==event && rd(0,pe_u32(head+0xc),copy,8) && !memcmp(copy,"abcdefgh",8));
    assert(rd(0,irp+0x70,stack,0x24) && stack[0]==0x0e && pe_u32(stack+4)==16 && pe_u32(stack+8)==8 && pe_u32(stack+0xc)==0x222000);
    assert(live_allocations()==before+2);                                  /* the IRP and the system buffer */
    call[1]=irp;assert(call_driver(call)==0xc0000010u);        /* the PCI PDO has no device control */
    assert(rd(0,iosb,status,8) && status[0]==0xc0000010u && !status[1] && r.event[0].count==1 && live_allocations()==before);
    /* METHOD_NEITHER and internal device control: the caller's pointers, IRP_MJ_INTERNAL_DEVICE_CONTROL. */
    io[0]=0x222003;io[6]=1;irp=(uint32_t)nt_op(OP_IOCTL,io,9);
    assert(irp && rd(0,irp,head,0x70) && !pe_u32(head+0xc) && !pe_u32(head+8) && pe_u32(head+0x3c)==outbuf);
    assert(rd(0,irp+0x70,stack,0x24) && stack[0]==0x0f && pe_u32(stack+0x10)==in);
    call[1]=irp;assert(call_driver(call)==0xc0000010u && live_allocations()==before);
    /* METHOD_OUT_DIRECT: an MDL of the pool output; memory the host cannot describe: NULL, nothing kept. */
    io[0]=0x222002;io[6]=0;irp=(uint32_t)nt_op(OP_IOCTL,io,9);
    assert(irp && rd(0,irp,head,0x70) && pe_u32(head+4) && !pe_u32(head+0x3c) && live_allocations()==before+3);
    call[1]=irp;assert(call_driver(call)==0xc0000010u && live_allocations()==before);
    io[4]=0x100000;assert(!nt_op(OP_IOCTL,io,9) && live_allocations()==before && ndis_host_live(&h));
    /* ObReferenceObjectByHandle on a ZwOpenFile handle: one FILE_OBJECT per handle, on the file system's device. */
    services.handle[0]=(__typeof__(services.handle[0])){.value=5,.access=0x120089,.live=true};
    uint32_t object_out=ndis_nt_pool(&r,0,16,7),object=0,device;
    uint32_t ref[6]={5,0x120089,0x5ff020,0,object_out,object_out+4},info[2];
    assert(nt_op(OP_OB_HANDLE,ref,6)==0 && rd(0,object_out,&object,4) && object && rd(0,object_out+4,info,8) && info[1]==0x120089);
    uint8_t file[0x70],dev[0xb8];
    assert(rd(0,object,file,0x70) && pe_u16(file)==5 && pe_u16(file+2)==0x70);
    device=(uint32_t)nt_op(OP_RELATED,&object,1);
    assert(device==pe_u32(file+4) && rd(0,device,dev,0xb8) && pe_u16(dev)==3 && pe_u32(dev+0x2c)==8 && dev[0x30]==1);
    ref[2]=0;uint32_t second=0;assert(nt_op(OP_OB_HANDLE,ref,6)==0 && rd(0,object_out,&second,4) && second==object);
    uint32_t io2[9]={0x222000,device,0,0,0,0,0,event,iosb};irp=(uint32_t)nt_op(OP_IOCTL,io2,9);
    call[0]=device;call[1]=irp;assert(irp && call_driver(call)==0xc0000010u);
    assert(nt_op(46,&object,1)==1 && ndis_nt_allocation_at(&r,object) && nt_op(46,&object,1)==0 && !ndis_nt_allocation_at(&r,object));
    ref[0]=6;assert(nt_op(OP_OB_HANDLE,ref,6)==0xc0000008u && rd(0,object_out,&second,4) && !second);   /* unknown handle */
    ref[0]=5;ref[2]=0x5ff040;assert(nt_op(OP_OB_HANDLE,ref,6)==0xc0000024u);                        /* another type */
    /* PnP notification: interface class and hardware profile registered, target device of a file, other categories. */
    uint32_t guid=ndis_nt_pool(&r,0,16,8),entry_out=ndis_nt_pool(&r,0,4,9),entry=0;assert(wr(0,guid,"0123456789abcdef",16));
    uint32_t pnp[7]={2,1,guid,0x210000,0x100000+ALLOCATE,0x1234,entry_out};
    assert(nt_op(OP_PNP_REGISTER,pnp,7)==0 && rd(0,entry_out,&entry,4) && entry && services.pnp[0].live && services.pnp[0].category==2);
    pnp[0]=1;uint32_t entry2;assert(nt_op(OP_PNP_REGISTER,pnp,7)==0 && rd(0,entry_out,&entry2,4) && entry2!=entry);
    assert(nt_op(OP_PNP_UNREGISTER,&entry,1)==0 && nt_op(OP_PNP_UNREGISTER,&entry2,1)==0 && !services.pnp[0].live);
    ref[2]=0x5ff020;assert(nt_op(OP_OB_HANDLE,ref,6)==0 && rd(0,object_out,&object,4));
    pnp[0]=3;pnp[2]=object;assert(nt_op(OP_PNP_REGISTER,pnp,7)==0xc0000010u);
    pnp[0]=0;assert(nt_op(OP_PNP_REGISTER,pnp,7)==0xc00000bbu);pnp[0]=4;assert(nt_op(OP_PNP_REGISTER,pnp,7)==0xc00000bbu);
    /* IoGetDeviceProperty of the PDO. */
    uint8_t data[1024];uint32_t result=0;
    assert(!r21_property(r21_pdo,1,1024,data,&result) && r21_wide_is(data,"PCI\\VEN_10EC&DEV_8139&SUBSYS_813910EC&REV_10"));
    unsigned strings=0;for(uint32_t i=0;i+1<result;i+=2) if(!data[i] && !data[i+1]) strings++;
    assert(strings==5 && !data[result-1] && !data[result-2] && !data[result-3] && !data[result-4]);  /* four IDs and the list end */
    assert(!r21_property(r21_pdo,2,1024,data,&result) && r21_wide_is(data,"PCI\\VEN_10EC&DEV_8139&REV_10"));
    strings=0;for(uint32_t i=0;i+1<result;i+=2) if(!data[i] && !data[i+1]) strings++;assert(strings==8);
    assert(!r21_property(r21_pdo,0,1024,data,&result) && r21_wide_is(data,"Realtek RTL8139 Family PCI Fast Ethernet NIC"));
    assert(!r21_property(r21_pdo,5,1024,data,&result) && r21_wide_is(data,"Net") && result==8);
    assert(!r21_property(r21_pdo,6,1024,data,&result) && r21_wide_is(data,"{4D36E972-E325-11CE-BFC1-08002BE10318}"));
    assert(!r21_property(r21_pdo,10,1024,data,&result) && r21_wide_is(data,"PCI bus 0, device 3, function 1"));
    assert(!r21_property(r21_pdo,12,1024,data,&result) && result==16 && pe_u32(data)==0xc8ebdfb0u);
    assert(!r21_property(r21_pdo,13,1024,data,&result) && result==4 && pe_u32(data)==5);
    assert(!r21_property(r21_pdo,14,1024,data,&result) && pe_u32(data)==0);
    assert(!r21_property(r21_pdo,15,1024,data,&result) && r21_wide_is(data,"PCI"));
    assert(!r21_property(r21_pdo,16,1024,data,&result) && pe_u32(data)==0x30001);
    assert(!r21_property(r21_pdo,19,1024,data,&result) && pe_u32(data)==1);
    assert(r21_property(r21_pdo,13,3,data,&result)==0xc0000023u && result==4);          /* too small: the size */
    assert(r21_property(r21_pdo,9,1024,data,&result)==0xc0000034u);                     /* no friendly name */
    assert(r21_property(r21_pdo,21,1024,data,&result)==0xc00000f0u);                    /* not provided */
    assert(r21_property(r21_fdo,1,1024,data,&result)==0xc0000010u && ndis_host_live(&h)); /* NDIS's FDO: no device node */
    /* Round 34: the same PDO on ISA answers CM data without a PCI callback. */
    struct ndis_isa_identity isa={.origin=NDIS_ISA_PNP,.device_id="ISAPNP\\AWL4800",
        .hardware_ids="ISAPNP\\AWL4800\0*AWL4800\0",.compatible_ids="*PNP80D6\0"};
    struct ndis_cm_assignment assigned={.count=2,.item={{.type=NDIS_CM_IO,.start=0x300,.length=32},
                                                        {.type=NDIS_CM_IRQ,.start=11,.length=1}}};
    services.isa=&isa;services.isa_resources=&assigned;services.pci=NULL;
    assert(!r21_property(r21_pdo,1,1024,data,&result) && r21_wide_is(data,"ISAPNP\\AWL4800"));
    assert(!r21_property(r21_pdo,2,1024,data,&result) && r21_wide_is(data,"*PNP80D6"));
    assert(!r21_property(r21_pdo,3,1024,data,&result) && result==52 && pe_u32(data+4)==1 && pe_u32(data+16)==2);
    assert(r21_property(r21_pdo,4,1024,data,&result)==0xc00000bbu);
    assert(!r21_property(r21_pdo,12,1024,data,&result) && result==16 && pe_u32(data)==0xe676f854u);
    assert(!r21_property(r21_pdo,13,1024,data,&result) && pe_u32(data)==1);
    assert(!r21_property(r21_pdo,15,1024,data,&result) && r21_wide_is(data,"ISAPNP"));
    assert(r21_property(r21_pdo,16,1024,data,&result)==0xc0000034u); /* no fabricated PCI address */
    isa.origin=NDIS_ISA_ROOT;strcpy(isa.device_id,"ROOT\\NET\\0000");
    assert(!r21_property(r21_pdo,13,1024,data,&result) && pe_u32(data)==1);
    assert(!r21_property(r21_pdo,15,1024,data,&result) && r21_wide_is(data,"ROOT"));
    isa.origin=NDIS_ISA_ACPI;strcpy(isa.device_id,"ACPI\\SMCF010");
    assert(!r21_property(r21_pdo,12,1024,data,&result) && pe_u32(data)==0xb091a08au);
    assert(!r21_property(r21_pdo,13,1024,data,&result) && pe_u32(data)==13);
    assert(!r21_property(r21_pdo,3,1024,data,&result) && pe_u32(data+4)==0);
    services.isa=NULL;services.isa_resources=NULL;services.pci=irp_pci;
    /* The error log: a packet of the requested size for a device or driver object; written to the log and freed. */
    uint32_t log[2]={r21_pdo,0x30};uint32_t packet=(uint32_t)nt_op(OP_ERRLOG_ALLOC,log,2);
    uint8_t p[0x30]={0};p[0]=0x0e;pe_put32(p+0xc,0xc0040001u);pe_put32(p+0x10,7);pe_put32(p+0x14,0xc0000001u);
    assert(packet && wr(0,packet,p,0x30) && nt_op(OP_ERRLOG_WRITE,&packet,1)==0 && !ndis_nt_allocation_at(&r,packet));
    assert(r21_lines && strstr(r21_line,"code C0040001") && strstr(r21_line,"unique 00000007"));
    log[1]=0x2f;assert(!nt_op(OP_ERRLOG_ALLOC,log,2));log[1]=241;assert(!nt_op(OP_ERRLOG_ALLOC,log,2));
    log[0]=0;log[1]=0x30;assert(!nt_op(OP_ERRLOG_ALLOC,log,2));log[0]=event;assert(!nt_op(OP_ERRLOG_ALLOC,log,2)); /* no I/O object */
    log[0]=r21_pdo;log[1]=240;packet=(uint32_t)nt_op(OP_ERRLOG_ALLOC,log,2);assert(packet && ndis_host_live(&h));
    unsigned faults=0;
    for(unsigned bad=0;bad<11;bad++) {
        r21_setup();uint32_t x=ndis_nt_pool(&r,0,64,1),built=irp_build(r21_pdo,0x1b,0,0);assert(built);
        uint32_t y[9]={0};
        if(bad==0) (void)nt_op(OP_CLEAR,&x,1);                                     /* not an event */
        if(bad==1) (void)nt_op(OP_FREE_IRP,&built,1);                              /* the I/O manager's IRP */
        if(bad==2) (void)nt_op(OP_FREE_IRP,&x,1);                                  /* not an IRP */
        if(bad==3) { uint32_t a2[2]={1,0};y[0]=(uint32_t)nt_op(OP_ALLOC_IRP,a2,2);uint32_t routine=0x7000;
                     assert(wr(0,y[0]+0x38,&routine,4));(void)r21_cancel(y[0]); } /* a cancel routine outside the image (round 23) */
        if(bad==4) (void)nt_op(OP_RELATED,&x,1);                                   /* not a FILE_OBJECT */
        if(bad==5) (void)nt_op(OP_PNP_UNREGISTER,&x,1);                            /* not a registration */
        if(bad==6) { uint32_t q[7]={2,0,x,0,0x7000,0,x+16};(void)nt_op(OP_PNP_REGISTER,q,7); } /* callback not code */
        if(bad==7) (void)nt_op(OP_ERRLOG_WRITE,&x,1);                              /* not a packet */
        if(bad==8) { uint32_t q[5]={x,1,64,x,x+32};(void)nt_op(OP_DEVICE_PROPERTY,q,5); } /* not a device */
        if(bad==9) { uint32_t q[6]={5,0,0,0,0,0};(void)nt_op(OP_OB_HANDLE,q,6); }   /* no Object output */
        if(bad==10) { uint32_t q[9]={0x222000,x,0,0,0,0,0,0,0};(void)nt_op(OP_IOCTL,q,9); } /* not a DEVICE_OBJECT */
        assert(!ndis_host_live(&h));faults++;
    }
    free(r21_manifest);r21_manifest=0;
    printf("PASS NT round 21 IRP/PnP group: KeClearEvent, IoAllocateIrp/IoFreeIrp/IoCancelIrp, IoBuildDeviceIoControlRequest "
           "(buffered, neither, internal, out-direct, undescribable output), FILE_OBJECTs by handle on the file system device, "
           "PnP notification categories, IoGetDeviceProperty of the PCI PDO, the error log; %u contained faults\n",faults);
}
/* fx-ndis round 20: NdisMAllocateSharedMemoryAsync (ReactOS memory.c). */
static void shared_async(void)
{
    mp_setup(false);allocate_calls=0;
    uint32_t a[4]={mp.adapter,256,1,0x1234};
    assert(svc(NDIS_OP_NdisMAllocateSharedMemoryAsync,a,4)==NDIS_FAILURE && ndis_host_live(&h)); /* no handler */
    mp.chars.allocate_complete=0x100000+ALLOCATE;
    unsigned before=live_allocations();
    assert(svc(NDIS_OP_NdisMAllocateSharedMemoryAsync,a,4)==NDIS_PENDING);
    for(unsigned i=0;i<20 && !allocate_calls;i++) tick();
    ndis_mp_poll(&mp);
    assert(allocate_calls==1 && allocated[0]==mp.context && allocated[1] && allocated[3]==256 && allocated[4]==0x1234);
    assert(allocate_irql==2);                                                  /* DISPATCH_LEVEL */
    int i=-1;for(unsigned k=0;k<16;k++) if(ns.shared[k].live && ns.shared[k].address==allocated[1]) i=(int)k;
    assert(i>=0 && ns.shared[i].physical==allocated_physical && ns.shared[i].bytes==256);
    assert(!ndis_nt_allocation_at(&r,allocated[2]) && live_allocations()==before+1); /* the PA record went back */
    uint32_t f[6]={mp.adapter,256,1,allocated[1],allocated_physical,0};assert(!svc(NDIS_OP_NdisMFreeSharedMemory,f,6));
    assert(live_allocations()==before);
    /* Round 21 (decision 2): an uncached request is served write-back (x86 DMA is cache-coherent). */
    a[2]=0;assert(svc(NDIS_OP_NdisMAllocateSharedMemoryAsync,a,4)==NDIS_PENDING);
    for(unsigned k=0;k<20 && allocate_calls<2;k++) tick();
    ndis_mp_poll(&mp);
    assert(allocate_calls==2 && allocated[1] && allocated_physical && live_allocations()==before+1);
    i=-1;for(unsigned k=0;k<16;k++) if(ns.shared[k].live && ns.shared[k].address==allocated[1]) i=(int)k;
    assert(i>=0 && !ns.shared[i].cached && ns.shared[i].physical==allocated_physical);
    uint32_t g[6]={mp.adapter,256,0,allocated[1],allocated_physical,0};assert(!svc(NDIS_OP_NdisMFreeSharedMemory,g,6));
    assert(live_allocations()==before);
    a[0]=mp.adapter+4;(void)svc(NDIS_OP_NdisMAllocateSharedMemoryAsync,a,4);assert(!ndis_host_live(&h)); /* foreign handle */
    puts("PASS NDIS round 20 NdisMAllocateSharedMemoryAsync: pending, completion at DISPATCH_LEVEL with VA/PA/length/context, "
         "record reclaimed, uncached served write-back (round 21), no handler fails, foreign handle faults");
}
/* fx-ndis round 20: contiguous memory (operations 104-106). */
#define OP_CONTIGUOUS_ALLOCATE 104u
#define OP_CONTIGUOUS_FREE 105u
#define OP_PHYSICAL_ADDRESS 106u
static uint32_t contiguous(uint32_t bytes,uint32_t low,uint32_t high,uint32_t boundary,uint32_t cache)
{ uint32_t a[8]={bytes,low,0,high,0,boundary,0,cache};return (uint32_t)nt_op(OP_CONTIGUOUS_ALLOCATE,a,8); }
static void contiguous_services(void)
{
    mp_setup(false);services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000};
    unsigned before=live_allocations();
    uint32_t va=contiguous(5000,0,UINT32_MAX,0,1);assert(va && !(va&4095) && live_allocations()==before+1);
    uint32_t physical=(uint32_t)nt_op(OP_PHYSICAL_ADDRESS,&va,1),inside=va+100;
    assert(physical && !(physical&4095) && nt_op(OP_PHYSICAL_ADDRESS,&inside,1)==physical+100);
    assert(services.contiguous[0].live && services.contiguous[0].bytes==8192 && services.contiguous[0].pin.pages==2);
    uint32_t image_va=0x100000;assert(nt_op(OP_PHYSICAL_ADDRESS,&image_va,1)==0);              /* not pool memory */
    uint32_t f[3]={va,5000,1};assert(nt_op(OP_CONTIGUOUS_FREE,f,3)==0 && live_allocations()==before && !services.contiguous[0].live);
    for(uint32_t cache=0;cache<=5;cache++) {                                               /* round 21: all served write-back */
        uint32_t block=contiguous(4096,0,UINT32_MAX,0,cache);assert(block && !(block&4095));
        uint32_t g[3]={block,4096,cache};assert(nt_op(OP_CONTIGUOUS_FREE,g,3)==0);
    }
    assert(!contiguous(4096,0,UINT32_MAX,0,6) && !contiguous(4096,0,UINT32_MAX,0,0x80000000u)); /* MmMaximumCacheType, invalid */
    assert(contiguous(4096,0,UINT32_MAX,0,3));                                             /* hardware-coherent cached */
    assert(!contiguous(4096,0,0xfff,0,1) && !contiguous(4096,0xf0000000u,UINT32_MAX,0,1));   /* outside the range */
    assert(!contiguous(8192,0,UINT32_MAX,4096,1) && contiguous(4096,0,UINT32_MAX,4096,1));   /* boundary */
    assert(!contiguous(0,0,UINT32_MAX,0,1) && live_allocations()==before+2 && ndis_host_live(&h));
    uint32_t bad[3]={0x123000,4096,1};(void)nt_op(OP_CONTIGUOUS_FREE,bad,3);assert(!ndis_host_live(&h)); /* foreign */
    puts("PASS NT round 20 contiguous memory: page-aligned pinned blocks, physical translation, cache types (round 21: MmNonCached to MmUSWCCached served write-back), range and boundary, foreign free faults");
}
/* fx-ndis round 20: WMI registration/tracing and the cancel spin lock. */
static void wmi_services(void)
{
    mp_setup(false);services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000};
    uint32_t a[5]={0x20d000,1};assert(nt_op(107,a,2)==0);                       /* WMIREG_ACTION_REGISTER */
    a[1]=0x80000001u;assert(nt_op(107,a,2)==0);a[1]=2;assert(nt_op(107,a,2)==0);
    a[1]=9;assert(nt_op(107,a,2)==0xc000000du);
    uint32_t out=ndis_nt_pool(&r,0,16,1),sentinel=0x1234;assert(wr(0,out+8,&sentinel,4));
    uint32_t q[5]={2,out,16,out+8,0};assert(nt_op(108,q,5)==0xc0000008u && rd(0,out+8,&sentinel,4) && !sentinel);
    q[3]=0;assert(nt_op(108,q,5)==0xc0000008u);
    assert(nt_op(109,a,0)==0xc0000008u && ndis_host_live(&h));
    uint8_t previous;assert(ndis_nt_raise(&r,2,&previous) && !previous);services.cancel_lock=true;uint32_t irql=0;assert(nt_op(110,&irql,1)==0 && !services.cancel_lock && h.irql==0);
    (void)nt_op(110,&irql,1);assert(!ndis_host_live(&h));                     /* not held */
    puts("PASS NT round 20 WMI and cancel lock: registration actions, no trace logger (INVALID_HANDLE), cancel-lock release and misuse");
}
/* fx-ndis round 20: NdisIMCopySend(Complete)PerPacketInfo. */
static void per_packet_info(void)
{
    mp_setup(false);
    uint32_t src=ndis_mp_packet_alloc(&mp,0,16),dst=ndis_mp_packet_alloc(&mp,0,16);assert(src && dst);
    struct ndis_packet32 p;assert(rd(0,src,&p,sizeof(p)) && p.oob==72);
    uint32_t info[12];for(unsigned i=0;i<12;i++) info[i]=0x1000+i;
    assert(wr(0,src+p.oob+32,info,48));
    uint32_t a[2]={dst,src},got[12];
    assert(!svc(NDIS_OP_NdisIMCopySendPerPacketInfo,a,2) && rd(0,dst+72+32,got,48) && !memcmp(got,info,48));
    info[6]=0x8100;assert(wr(0,src+p.oob+32,info,48));                         /* Ieee8021QInfo */
    assert(!svc(NDIS_OP_NdisIMCopySendCompletePerPacketInfo,a,2) && rd(0,dst+72+32,got,48) && got[6]==0x8100);
    a[1]=0xbffffff0;(void)svc(NDIS_OP_NdisIMCopySendPerPacketInfo,a,2);assert(!ndis_host_live(&h)); /* unreadable source */
    puts("PASS NDIS round 20 per-packet info: send and send-complete copies of the 12 NDIS 5.1 extension slots, unreadable packet faults");
}
/* fx-ndis round 20: NdisOpenProtocolConfiguration on the service view. */
static uint32_t protocol_open(uint32_t buf,const char *section,uint32_t *handle)
{
    config_name(buf,section);uint32_t a[3]={buf,buf+4,buf+16},sentinel=0x12345678;
    assert(wr(0,buf+4,&sentinel,4) && !svc(NDIS_OP_NdisOpenProtocolConfiguration,a,3));
    assert(rd(0,buf+4,handle,4));return config_status(buf);
}
static void protocol_configuration(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;
    const char *keys[]={"service/","service/Parameters","adapter/"};const char *names[]={"Mode","Speed","Mode"};
    configuration.parameter_count=3;
    for(unsigned i=0;i<3;i++) { struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,keys[i]);strcpy(p->name,names[i]);
                                p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)(20+i); }
    strcpy(configuration.service,"NetWlan");ns.parameters=CONFIG;config_sync();
    uint32_t buf=ndis_nt_pool(&r,0,512,1),handle,v[3];assert(buf);
    assert(protocol_open(buf,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\netwlan",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"mode",0,v)==NDIS_SUCCESS && v[1]==20);              /* the service key's value */
    uint32_t params=config_child(buf,handle,"Parameters",NDIS_SUCCESS);
    assert(config_read_as(buf,params,"Speed",0,v)==NDIS_SUCCESS && v[1]==21);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&params,1) && !svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\NETWLAN",&handle)==NDIS_SUCCESS);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    const char *absent[]={"System\\CurrentControlSet\\Services\\Class\\Net\\0000","System\\CurrentControlSet\\Services\\NetWlan\\Parameters",
                          "System\\CurrentControlSet\\Services\\Other","\\Registry\\Machine\\Software","NetWlan",""};
    for(unsigned i=0;i<sizeof(absent)/sizeof(absent[0]);i++) assert(protocol_open(buf,absent[i],&handle)==NDIS_FAILURE && handle==0x12345678);
    uint32_t root=config_root(buf);assert(config_read_as(buf,root,"Mode",0,v)==NDIS_SUCCESS && v[1]==22); /* the adapter view */
    assert(ndis_host_live(&h));
    puts("PASS NDIS round 20 NdisOpenProtocolConfiguration: the service key absolute or below HKLM, its subkeys, other keys fail");
}
/* fx-ndis round 30 (Intel ANS stage (b)): a protocol in its own package opens its own service key (that record's
 * "service/" values), the adapter's service key still the adapter's; its DriverEntry's wrapper is its own. */
static void round30_component_views(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=1;
    struct ndp_parameter *own=ndp_parameter_mut(&configuration,0);strcpy(own->key,"service/");strcpy(own->name,"Mode");
    own->type=NDP_DWORD;own->bytes=4;own->data[0]=20;strcpy(configuration.service,"E1000");ns.parameters=CONFIG;config_sync();
    /* The protocol package's record: one "service/" DWORD in its tail (config_sync's layout). */
    size_t total=sizeof(struct ndp_manifest)+sizeof(struct ndp_value)+4;
    struct ndp_manifest *protocol=calloc(1,total);assert(protocol);
    protocol->version=NDP_VERSION;protocol->size=(uint32_t)total;protocol->parameter_count=1;protocol->tail.value_pool=4;
    protocol->tail.kind=NDP_KIND_PROTOCOL;strcpy(protocol->service,"iANSProtocol");
    struct ndp_value *pv=(struct ndp_value *)NDP_TAIL_MUT(protocol);strcpy(pv->key,"service/");strcpy(pv->name,"Mode");
    pv->type=NDP_DWORD;pv->bytes=4;((uint8_t *)(pv+1))[0]=7;ns.component[0].protocol=protocol;ns.component_count=1;
    uint32_t buf=ndis_nt_pool(&r,0,512,1),handle,v[3];assert(buf);
    assert(protocol_open(buf,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\iansprotocol",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Mode",0,v)==NDIS_SUCCESS && v[1]==7);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\E1000",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Mode",0,v)==NDIS_SUCCESS && v[1]==20);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    /* The component's DriverEntry: NdisMInitializeWrapper gives it a wrapper of its own (the miniport's is
     * untouched), its unload handler is recorded once, NdisTerminateWrapper on it is accepted. */
    ns.component_entry=1;
    uint32_t w[4]={buf+32,0x20d000,0x20d100,0};assert(!svc(NDIS_OP_NdisInitializeWrapper,w,4));
    uint32_t wrapper=0;assert(rd(0,buf+32,&wrapper,4));assert(wrapper && wrapper==ns.component[0].wrapper && wrapper!=mp.wrapper);
    uint32_t u[2]={wrapper,0x401000};assert(!svc(NDIS_OP_NdisMRegisterUnloadHandler,u,2) && ns.component[0].unload==0x401000);
    uint32_t t[2]={wrapper,0};assert(!svc(NDIS_OP_NdisTerminateWrapper,t,2) && ns.component[0].wrapper_closed);
    assert(ndis_host_live(&h));
    (void)svc(NDIS_OP_NdisMRegisterUnloadHandler,u,2);assert(!ndis_host_live(&h));            /* a second unload handler */
    ns.component_entry=0;memset(ns.component,0,sizeof(ns.component));ns.component_count=0;free(protocol);
    puts("PASS NDIS round 30 component views: a protocol package's own service key, the adapter's kept, the component wrapper and unload handler");
}
/* fx-ndis round 31 (lead decisions 2 and 5, stage (c)): two protocols in one host: NdisOpenProtocolConfiguration
 * routes by the protocol the path names (its service key, its per-binding key); a virtual miniport instance reads
 * its own instance key (the protocol's "instance/{GUID}") before the virtual package's defaults; writes are kept
 * under the component ("#<c>/<view>/..."). */
struct r31_value { const char *key,*name;uint32_t value; };
static struct ndp_manifest *r31_record(const char *service,uint32_t kind,const struct r31_value *v,unsigned n)
{
    size_t total=sizeof(struct ndp_manifest)+n*sizeof(struct ndp_value)+n*4;
    struct ndp_manifest *m=calloc(1,total);assert(m);
    m->version=NDP_VERSION;m->size=(uint32_t)total;m->parameter_count=n;m->tail.value_pool=n*4;m->tail.kind=kind;strcpy(m->service,service);
    struct ndp_value *pv=(struct ndp_value *)NDP_TAIL_MUT(m);uint8_t *pool=(uint8_t *)(pv+n);
    for(unsigned i=0;i<n;i++) {
        strcpy(pv[i].key,v[i].key);strcpy(pv[i].name,v[i].name);pv[i].type=NDP_DWORD;pv[i].bytes=4;pv[i].offset=i*4;memcpy(pool+i*4,&v[i].value,4);
    }
    return m;
}
static void round31_services(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=1;
    struct ndp_parameter *own=ndp_parameter_mut(&configuration,0);strcpy(own->key,"service/");strcpy(own->name,"Mode");
    own->type=NDP_DWORD;own->bytes=4;own->data[0]=20;strcpy(configuration.service,"E1000");ns.parameters=CONFIG;config_sync();
    const struct r31_value p0[]={{"service/","Mode",7},{"binding/{AAAA}","Speed",1},{"instance/{V1}","VlanID",5},{"instance/{V1}\\Team","Size",2}};
    const struct r31_value p1[]={{"service/","Mode",9},{"binding/{AAAA}","Speed",2}};
    const struct r31_value vp[]={{"adapter/","VlanID",1},{"adapter/","Mtu",1500}};
    struct ndp_manifest *proto0=r31_record("iANSProtocol",NDP_KIND_PROTOCOL,p0,4),*proto1=r31_record("Other",NDP_KIND_PROTOCOL,p1,2);
    struct ndp_manifest *virt=r31_record("iANSMiniport",NDP_KIND_VIRTUAL,vp,2);
    ns.component[0].protocol=proto0;ns.component[0].virtual_package=virt;ns.component[1].protocol=proto1;ns.component_count=2;
    static struct ndis_binding engine;memset(&engine,0,sizeof(engine));
    engine.adapter[0].live=true;strcpy(engine.adapter[0].name,"\\Device\\{AAAA}");strcpy(engine.instance[0].name,"\\Device\\{V1}");
    ns.binding=&engine;
    uint32_t buf=ndis_nt_pool(&r,0,512,1),handle,v[3];assert(buf);
    /* Each protocol's own service key. */
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\Other",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Mode",0,v)==NDIS_SUCCESS && v[1]==9);assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\iANSProtocol",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Mode",0,v)==NDIS_SUCCESS && v[1]==7);assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    /* The per-binding key of each: its own record's values; a write is kept under its component. */
    ns.ops.config_write=test_config_write;ns.ops.config_value=test_config_value;written_reset();
    assert(protocol_open(buf,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Other\\Parameters\\Adapters\\{AAAA}",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Speed",0,v)==NDIS_SUCCESS && v[1]==2);
    assert(config_write_call(buf,handle,"Speed",0,3,0,0)==NDIS_SUCCESS && written_count==1 && !strcmp(written[0].key,"#1/binding/{AAAA}"));
    assert(config_read_as(buf,handle,"Speed",0,v)==NDIS_SUCCESS && v[1]==3);              /* the written value wins */
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters\\Adapters\\{AAAA}",&handle)==NDIS_SUCCESS);
    assert(config_read_as(buf,handle,"Speed",0,v)==NDIS_SUCCESS && v[1]==1);               /* not the other protocol's write */
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\Third\\Parameters\\Adapters\\{AAAA}",&handle)==NDIS_FAILURE);
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\Other\\Parameters\\Adapters\\{BBBB}",&handle)==NDIS_FAILURE);
    /* A protocol's service-key write. */
    assert(protocol_open(buf,"System\\CurrentControlSet\\Services\\iANSProtocol",&handle)==NDIS_SUCCESS);
    assert(config_write_call(buf,handle,"Team",0,1,0,0)==NDIS_SUCCESS && !strcmp(written[1].key,"#0/service/"));
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
    /* The virtual instance \Device\{V1}: its instance key first, the virtual package's defaults after; its
     * subkey; its write under "#0/instance/{V1}". */
    static struct ndis_upper upper;memset(&upper,0,sizeof(upper));upper.instance[0]=&mp;ns.upper=&upper;mp.virtual_adapter=true;
    uint32_t root=config_root(buf);
    assert(config_read_as(buf,root,"VlanID",0,v)==NDIS_SUCCESS && v[1]==5);
    assert(config_read_as(buf,root,"Mtu",0,v)==NDIS_SUCCESS && v[1]==1500);
    assert(config_read_as(buf,root,"Mode",0,v)==NDIS_FAILURE);
    uint32_t team=config_child(buf,root,"team",NDIS_SUCCESS);assert(config_read_as(buf,team,"Size",0,v)==NDIS_SUCCESS && v[1]==2);
    assert(config_write_call(buf,team,"Size",0,4,0,0)==NDIS_SUCCESS && !strcmp(written[2].key,"#0/instance/{V1}\\Team"));
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&team,1));assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1));
    /* An instance its notify object wrote nothing for: the virtual package's defaults; its writes still go to its
     * own instance key, as each Windows virtual adapter has its own driver key. */
    strcpy(engine.instance[0].name,"\\Device\\{V2}");root=config_root(buf);
    assert(config_read_as(buf,root,"VlanID",0,v)==NDIS_SUCCESS && v[1]==1);
    assert(config_write_call(buf,root,"Mtu",0,9000,0,0)==NDIS_SUCCESS && !strcmp(written[3].key,"#0/instance/{V2}"));
    assert(config_read_as(buf,root,"Mtu",0,v)==NDIS_SUCCESS && v[1]==9000);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&root,1));
    assert(ndis_host_live(&h));
    mp.virtual_adapter=false;ns.upper=0;ns.binding=0;written_reset();ns.ops.config_write=0;ns.ops.config_value=0;
    memset(ns.component,0,sizeof(ns.component));ns.component_count=0;free(proto0);free(proto1);free(virt);
    puts("PASS NDIS round 31 component configuration: each protocol's service and per-binding keys by the path's protocol, "
         "writes under their component, a virtual instance's own key before its package's defaults");
}
/* fx-ndis round 22: KDPC/KTIMER, the cancel lock, remove locks and the
 * IofCompleteRequest walk calling completion routines (the loop's call
 * requests and resumptions as the veneer makes them). */
#define R22_DPC_INIT 123u
#define R22_DPC_INSERT 124u
#define R22_DPC_REMOVE 125u
#define R22_TIMER_INIT 126u
#define R22_TIMER_INIT_EX 127u
#define R22_SET_TIMER 128u
#define R22_SET_TIMER_EX 129u
#define R22_CANCEL_TIMER 130u
#define R22_CANCEL_LOCK 131u
#define R22_RELEASE_CANCEL_LOCK 110u
#define R22_LOCK_INIT 132u
#define R22_LOCK_ACQUIRE 133u
#define R22_LOCK_RELEASE 134u
#define R22_LOCK_WAIT 135u
static uint64_t r22_loop(unsigned op,uint32_t phase,uint32_t x,uint32_t y,uint32_t call[4])
{
    uint32_t a[3]={phase,x,y};uint64_t v=nt_op(op,a,3);
    if(call) { memset(call,0,16);if(v>>32) memcpy(call,memory+0xe800+12,16); }
    return v;
}
static unsigned r22_dpc_index(uint32_t object)
{ for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r.dpc[i].live && r.dpc[i].address==object) return i;return NDIS_NT_OBJECTS; }
static void round22_nt_services(void)
{
    unsigned faults=0;
    r21_setup();
    /* KeInitializeDpc writes the KDPC; insert/remove report whether it was queued. */
    uint32_t dpc=ndis_nt_pool(&r,0,32,1),a[5]={dpc,0x100000+DPC,0x5150};uint8_t k[40];
    assert(nt_op(R22_DPC_INIT,a,3)==0 && rd(0,dpc,k,32) && pe_u16(k)==0x13 && k[3]==1 && pe_u32(k+12)==0x100000+DPC &&
           pe_u32(k+16)==0x5150 && r22_dpc_index(dpc)<NDIS_NT_OBJECTS);
    a[1]=7;a[2]=8;assert(nt_op(R22_DPC_INSERT,a,3)==1 && r.dpc[r22_dpc_index(dpc)].queued);
    assert(nt_op(R22_DPC_INSERT,a,3)==0);                                         /* already queued */
    assert(nt_op(R22_DPC_REMOVE,a,1)==1 && !r.dpc[r22_dpc_index(dpc)].queued && nt_op(R22_DPC_REMOVE,a,1)==0);
    /* KeInitializeTimerEx's dispatcher header; KeSetTimerEx/KeCancelTimer report the previous state. */
    uint32_t timer=ndis_nt_pool(&r,0,40,2),t[5]={timer,1};
    assert(nt_op(R22_TIMER_INIT_EX,t,2)==0 && rd(0,timer,k,40) && k[0]==9 && k[2]==10 && pe_u32(k+8)==timer+8 &&
           pe_u32(k+12)==timer+8 && !pe_u32(k+32) && !pe_u32(k+36));
    uint32_t set[5]={timer,(uint32_t)-10000,0xffffffffu,250,dpc};
    assert(nt_op(R22_SET_TIMER_EX,set,5)==0 && rd(0,timer,k,40) && pe_u32(k+16)==(uint32_t)-10000 && pe_u32(k+32)==dpc && pe_u32(k+36)==250);
    assert(nt_op(R22_SET_TIMER_EX,set,5)==1);
    assert(nt_op(R22_CANCEL_TIMER,t,1)==1 && nt_op(R22_CANCEL_TIMER,t,1)==0);
    /* A due timer queues its DPC (KeSetTimer: no period). */
    uint32_t once[4]={timer,(uint32_t)-10000,0xffffffffu,dpc};
    assert(nt_op(R22_SET_TIMER,once,4)==0);
    uint64_t saved=now;now+=20000;ndis_nt_poll(&r);now=saved;
    assert(r.dpc[r22_dpc_index(dpc)].queued && nt_op(R22_CANCEL_TIMER,t,1)==0);
    assert(nt_op(R22_DPC_REMOVE,a,1)==1);
    uint32_t plain=ndis_nt_pool(&r,0,40,3);assert(nt_op(R22_TIMER_INIT,&plain,1)==0 && rd(0,plain,k,40) && k[0]==8);
    /* The I/O manager's cancel lock: DISPATCH_LEVEL, the old IRQL returned, released with it. */
    uint32_t irql=ndis_nt_pool(&r,0,4,4);
    assert(nt_op(R22_CANCEL_LOCK,&irql,1)==0 && h.irql==2 && services.cancel_lock && rd(0,irql,k,1) && k[0]==0);
    uint32_t old=0;assert(nt_op(R22_RELEASE_CANCEL_LOCK,&old,1)==0 && h.irql==0 && !services.cancel_lock);
    /* Remove locks (free-build IO_REMOVE_LOCK, 24 bytes): init, acquire, release, removal with waiters. */
    uint32_t lock=ndis_nt_pool(&r,0,88,5),l[5]={lock,0x6b636f4c,0,0,24};
    assert(nt_op(R22_LOCK_INIT,l,5)==0 && rd(0,lock,k,8) && !k[0] && pe_u32(k+4)==1);
    assert(nt_op(R22_LOCK_ACQUIRE,l,5)==0 && nt_op(R22_LOCK_ACQUIRE,l,5)==0 && rd(0,lock+4,k,4) && pe_u32(k)==3);
    uint32_t w[3]={lock,0,24};
    /* The wait happens in a PASSIVE_LEVEL callback (the IRP_MN_REMOVE_DEVICE dispatch). */
    uint32_t token;struct ndis_host_event he;
    assert(ndis_host_enqueue(&h,NDIS_HOST_PASSIVE,0x100000,0,now/10,&token) && ndis_host_take(&h,now/10,&he));
    assert(nt_op(R22_LOCK_WAIT,w,3)==NDIS_NT_PENDING && rd(0,lock,k,8) && k[0]==1 && pe_u32(k+4)==1);  /* one holder left */
    assert(nt_op(R22_LOCK_ACQUIRE,l,5)==0xc0000056u && rd(0,lock+4,k,4) && pe_u32(k)==1);             /* STATUS_DELETE_PENDING */
    assert(r.wait[0].active && r.wait[0].object[0]==lock+8 && !r.wait[0].ready);
    assert(nt_op(R22_LOCK_RELEASE,w,3)==0 && rd(0,lock+4,k,4) && pe_u32(k)==0 && r.wait[0].ready);
    r.wait[0].active=false;
    unsigned e=0;while(e<NDIS_NT_OBJECTS && !(r.event[e].live && r.event[e].address==lock+8)) e++;
    assert(e<NDIS_NT_OBJECTS);
    assert(nt_op(R22_LOCK_ACQUIRE,l,5)==0xc0000056u && rd(0,lock+4,k,4) && pe_u32(k)==0);
    /* Without other holders the removal does not wait; the checked size
     * records its debug block; another size initialises nothing. */
    assert(nt_op(R22_LOCK_INIT,l,5)==0 && nt_op(R22_LOCK_ACQUIRE,l,5)==0 && nt_op(R22_LOCK_WAIT,w,3)==0 && rd(0,lock,k,8) && k[0]==1 && !pe_u32(k+4));
    l[2]=2;l[3]=100;l[4]=88;assert(nt_op(R22_LOCK_INIT,l,5)==0 && rd(0,lock+24,k,24) && pe_u32(k)==0x434f4c52u && pe_u32(k+4)==100 &&
                                   pe_u32(k+16)==0x6b636f4c);
    uint32_t junk=0xa5a5a5a5u;assert(wr(0,lock,&junk,4));l[4]=30;assert(nt_op(R22_LOCK_INIT,l,5)==0 && rd(0,lock,k,4) && pe_u32(k)==junk);
    l[0]=0;assert(nt_op(R22_LOCK_INIT,l,5)==0);
    assert(ndis_host_live(&h));
    /* The completion walk: a routine on the PDO's location (SL_INVOKE_ON_SUCCESS). */
    r21_setup();
    uint32_t event=ndis_nt_pool(&r,0,16,6),iosb=ndis_nt_pool(&r,0,8,7),buffer=ndis_nt_pool(&r,0,64,8),ev[3]={event,0,0};
    assert(nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);
    uint32_t irp=irp_build(r21_pdo,0x1b,event,iosb);assert(irp);
    irp_next(irp,0x0f,0,buffer,0,4,0x40,0x100000+DPC);
    { uint8_t st[0x24];assert(rd(0,irp+0x70,st,0x24));pe_put32(st+0x20,0xc0ffee);pe_put32(st+0x18,0x1234);assert(wr(0,irp+0x70,st,0x24)); }
    uint32_t call[4];uint8_t head[0x70],st[0x24];
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)==(uint64_t)3<<32 && call[0]==0x100000+DPC && call[1]==0 && call[2]==irp &&
           call[3]==0xc0ffee);
    assert(rd(0,irp,head,0x70) && head[0x23]==2 && pe_u32(head+0x60)==irp+0x70+0x24 && pe_u32(head+0x18)==0 && pe_u32(head+0x1c)==4);
    assert(rd(0,irp+0x70,st,0x24) && st[0]==0x1b && !st[1] && !st[3] && !pe_u32(st+4) && !pe_u32(st+8) && !pe_u32(st+0xc) &&
           !pe_u32(st+0x18) && pe_u32(st+0x1c)==0x100000+DPC && pe_u32(st+0x14)==r21_pdo);   /* IopClearStackLocation */
    assert(r22_loop(OP_IRP_CALL,1,0,irp,call)==0 && !(call[0]|call[1]));               /* finished: freed, IOSB, event */
    uint32_t status[2];assert(rd(0,iosb,status,8) && !status[0] && status[1]==4 && !ndis_nt_allocation_at(&r,irp));
    /* STATUS_MORE_PROCESSING_REQUIRED keeps the IRP; IofCompleteRequest then finishes it. */
    irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x0f,0,buffer,0,4,0xe0,0x100000+DPC);
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)>>32);
    assert(r22_loop(OP_IRP_CALL,1,0xc0000016u,irp,call)==0 && ndis_nt_allocation_at(&r,irp) && rd(0,irp,head,0x70) && head[0x23]==2);
    status[0]=status[1]=0xffffffffu;assert(wr(0,iosb,status,8));
    assert(r22_loop(OP_IRP_COMPLETE,2,irp,0,call)==0 && !ndis_nt_allocation_at(&r,irp) && rd(0,iosb,status,8) && !status[0]);
    /* The error path: SL_INVOKE_ON_ERROR only; the error recorded (SL_ERROR_RETURNED, Argument4). */
    static const uint8_t guid[16]={1};uint32_t g=ndis_nt_pool(&r,0,16,9);assert(wr(0,g,guid,16));
    irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x08,g,0x1c,buffer,0,0x40,0x100000+DPC);
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)==0xc00000bbu && !ndis_nt_allocation_at(&r,irp));  /* success-only: not called */
    irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x08,g,0x1c,buffer,0,0x80,0x100000+DPC);
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)>>32 && rd(0,irp+0x70,st,0x24) && st[3]==2 && pe_u32(st+0x10)==0xc00000bbu);
    assert(r22_loop(OP_IRP_CALL,1,0xc00000bbu,irp,call)==0xc00000bbu);
    /* Cancel with SL_INVOKE_ON_CANCEL on success. */
    irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x0f,0,buffer,0,4,0x20,0x100000+DPC);
    uint8_t one=1;assert(wr(0,irp+0x24,&one,1) && r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)>>32);
    assert(r22_loop(OP_IRP_CALL,1,0,irp,call)==0);
    /* An IoAllocateIrp IRP of two locations: the routine is called with the
     * device object of the location above; after a full walk CurrentLocation
     * is StackCount+2 and a second completion is MULTIPLE_IRP_COMPLETE_REQUESTS. */
    uint32_t sizes[2]={2,0};irp=(uint32_t)nt_op(112,sizes,2);assert(irp);
    /* IoSetNextIrpStackLocation: the driver's own location (2) becomes
     * current with its DeviceObject; the PDO's location (1) gets the routine. */
    uint8_t two=2;uint32_t own=irp+0x70+0x24,mine=0x7777,major=0x1b;
    assert(wr(0,irp+0x23,&two,1) && wr(0,irp+0x60,&own,4) && wr(0,own+0x14,&mine,4) && wr(0,irp+0x70,&major,1));
    irp_next(irp,0x0f,0,buffer,0,4,0x40,0x100000+DPC);
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)>>32 && call[1]==0x7777 && call[2]==irp);
    assert(rd(0,irp,head,0x70) && head[0x23]==2);
    assert(r22_loop(OP_IRP_CALL,1,0,irp,call)==0 && rd(0,irp,head,0x70) && head[0x23]==4 &&
           pe_u32(head+0x60)==irp+0x70+3*0x24 && ndis_nt_allocation_at(&r,irp));
    unsigned before_faults=faults;
    assert(r22_loop(OP_IRP_COMPLETE,2,irp,0,call)==NDIS_NT_INVALID && !ndis_host_live(&h));faults++;
    /* Contained faults: a resumption without a call, an unknown phase, a
     * routine at NULL, the IRP sent again while its routine runs, the
     * location moved by the routine, the IRP freed by a routine that did not
     * return STATUS_MORE_PROCESSING_REQUIRED. */
    for(unsigned bad=0;bad<6;bad++) {
        r21_setup();event=ndis_nt_pool(&r,0,16,6);iosb=ndis_nt_pool(&r,0,8,7);buffer=ndis_nt_pool(&r,0,64,8);ev[0]=event;
        assert(nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);
        irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x0f,0,buffer,0,4,0x40,bad==2?0:0x100000+DPC);
        if(bad==0) { (void)r22_loop(OP_IRP_CALL,1,0,irp,call); }
        else if(bad==1) { (void)r22_loop(OP_IRP_CALL,7,r21_pdo,irp,call); }
        else if(bad==2) { (void)r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call); }
        else {
            assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)>>32);
            if(bad==3) (void)r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call);
            if(bad==4) { uint8_t moved=1;assert(wr(0,irp+0x23,&moved,1));(void)r22_loop(OP_IRP_CALL,1,0,irp,call); }
            if(bad==5) { services.built[0].live=false;(void)r22_loop(OP_IRP_CALL,1,0,irp,call); }
        }
        assert(!ndis_host_live(&h));faults++;
    }
    (void)before_faults;
    printf("PASS NT round 22: KeInitializeDpc/KeInsertQueueDpc/KeRemoveQueueDpc, KeInitializeTimer(Ex)/KeSetTimer(Ex)/KeCancelTimer "
           "(header, previous state, DPC on expiry), cancel lock, remove locks (waiters, delete pending, checked block), "
           "IofCompleteRequest walk with completion routines (success, more processing, error record, cancel, StackCount+2, "
           "double completion); %u contained faults\n",faults);
}
/* fx-ndis round 23: NVNRM.SYS's group, operations 151-174. */
enum { R23_CONNECT=151,R23_DISCONNECT,R23_GET_DMA,R23_PUT_DMA,R23_ALLOC_COMMON,R23_FREE_COMMON,R23_ALLOC_CHANNEL,
       R23_FLUSH=160,R23_FREE_CHANNEL,R23_FREE_MAP,R23_MAP_TRANSFER,R23_ALIGNMENT,R23_COUNTER,R23_GET_SG,R23_PUT_SG=169,
       R23_CREATE_KEY,R23_SET_VALUE,R23_QUERY };
static unsigned r23_connects,r23_disconnects;static bool r23_refuse,r23_shared,r23_latched;
static uint32_t r23_routine,r23_context,r23_object,r23_released;
static int r23_connect(void *ctx,bool install,uint32_t routine,uint32_t context,uint32_t object,bool shared,bool latched)
{
    (void)ctx;
    if(install) { if(r23_refuse) return 0;r23_connects++;r23_routine=routine;r23_context=context;r23_object=object;
                  r23_shared=shared;r23_latched=latched;return 1; }
    r23_released=object;r23_disconnects++;return 1;
}
/* A callback loop's phase 0 (a stdcall entry's arguments at frame+56) and phase 1. */
static uint64_t r23_loop0(unsigned op,const uint32_t *p,unsigned n)
{ uint32_t f[22]={0};memcpy(f+14,p,n*4);return nt_op(op,f,14+n); }
static uint64_t r23_loop1(unsigned op,uint32_t status,uint32_t identity)
{ uint32_t f[3]={1,status,identity};return nt_op(op,f,3); }
static void r23_call(uint32_t out[8]) { memcpy(out,memory+0xe800+8,32); }
static uint32_t r23_wide(const char *text)
{
    size_t n=strlen(text);uint32_t at=ndis_nt_pool(&r,0,(uint32_t)(n+1)*2,0x57);assert(at);
    for(size_t i=0;i<=n;i++) { uint16_t u=(uint8_t)text[i];assert(wr(0,at+(uint32_t)i*2,&u,2)); }
    return at;
}
static int r23_wide_at(uint32_t at,const char *text)
{ for(unsigned i=0;;i++) { uint16_t u;assert(rd(0,at+i*2,&u,2));if(u!=(uint8_t)text[i]) return 0;if(!text[i]) return 1; } }
static void r23_registry_setup(void)
{
    mp_setup(false);written_reset();memset(&configuration,0,sizeof(configuration));configuration.version=7;
    const char *keys[]={"service/","service/","service/Parameters","service/Parameters\\Deep","adapter/","service/Parameters"};
    const char *names[]={"MaxDevices","Text","Speed","List","MaxDevices","Blob"};
    configuration.parameter_count=6;
    for(unsigned i=0;i<6;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(&configuration,i);strcpy(p->key,keys[i]);strcpy(p->name,names[i]);
        p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)(8+i);
    }
    struct ndp_parameter *t=ndp_parameter_mut(&configuration,1);t->type=NDP_STRING;t->bytes=5;memcpy(t->data,"Caf\351",5);
    t=ndp_parameter_mut(&configuration,3);t->type=NDP_MULTI_STRING;t->bytes=5;memcpy(t->data,"a\0b\0",5);
    t=ndp_parameter_mut(&configuration,5);t->type=NDP_BINARY;t->bytes=6;memcpy(t->data,"\1\2\3\4\5\6",6);
    ns.parameters=CONFIG;config_sync();strcpy(config_record->service,"nvnetbus");
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.parameters=config_record,
        .config_write=test_config_write,.config_value=test_config_value,.debug=r21_debug};
}
static uint32_t r23_create(uint32_t buf,uint32_t root,const char *path,uint32_t options,uint32_t *handle,uint32_t *disposition)
{
    uint8_t unicode[400];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),path,strlen(path),unicode,sizeof(unicode),&produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+64};
    uint32_t attrs[6]={24,root,buf+40,0x2c0,0,0},none=0x5555;
    assert(wr(0,buf+40,&name,8) && wr(0,buf+64,unicode,(unsigned)produced) && wr(0,buf+8,attrs,24) && wr(0,buf+4,&none,4));
    uint32_t a[7]={buf,0x2001f,buf+8,0,0,options,buf+4};uint32_t status=(uint32_t)nt_op(R23_CREATE_KEY,a,7);
    assert(rd(0,buf,handle,4) && rd(0,buf+4,disposition,4));return status;
}
static uint32_t r23_set(uint32_t buf,uint32_t key,const char *value,uint32_t type,const void *data,uint32_t bytes)
{
    uint8_t unicode[128];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),value,strlen(value),unicode,sizeof(unicode),&produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+600};
    assert(wr(0,buf+592,&name,8) && wr(0,buf+600,unicode,(unsigned)produced) && (!bytes || wr(0,buf+800,data,bytes)));
    uint32_t a[6]={key,buf+592,0,type,buf+800,bytes};return (uint32_t)nt_op(R23_SET_VALUE,a,6);
}
#define NT_BUFFER_TOO_SMALL_T 0xc0000023u
static unsigned created_live(void) { unsigned n=0;for(unsigned i=0;i<NDIS_NT_CREATED_KEYS;i++) n+=services.created[i].live;return n; }
static const char r23_root[]="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nvnetbus";
static void round23_interrupt_dma(unsigned *faults)
{
    r21_setup();
    services.connect=r23_connect;services.irq_line=11;r23_connects=r23_disconnects=0;r23_refuse=false;
    uint32_t out=ndis_nt_pool(&r,0,64,1),lock=ndis_nt_pool(&r,0,4,2),object;uint8_t k[0x40];
    /* IoConnectInterrupt on the host's line: vector 0x3b, IRQL 16 (0x30+11, 27-11). */
    uint32_t c[11]={out,0x100000+DPC,0x5150,0,0x3b,16,16,0,1,1,0};
    assert(nt_op(R23_CONNECT,c,11)==0 && rd(0,out,&object,4) && object && r23_connects==1 && r23_routine==0x100000+DPC &&
           r23_context==0x5150 && r23_object==object);
    assert(rd(0,object,k,0x40) && pe_u16(k)==22 && pe_u16(k+2)==0x1e4 && pe_u32(k+4)==object+4 && pe_u32(k+0xc)==0x100000+DPC &&
           pe_u32(k+0x10)==0x5150 && pe_u32(k+0x18)==UINT32_MAX && pe_u32(k+0x1c)==object+0x14 && pe_u32(k+0x24)==0x3b &&
           k[0x28]==16 && k[0x29]==16 && k[0x2b]==1 && k[0x2d]==1 && !pe_u32(k+0x30) && pe_u32(k+0x38)==UINT32_MAX);
    assert(r23_shared && !r23_latched);
    /* Round 24 (lead decision 2): further connections chain on the line (the
     * native owner decides sharing; four objects per host); a refused
     * chaining (ShareVector or Mode differ) is STATUS_INVALID_PARAMETER. */
    uint32_t chained[3];
    for(unsigned i=0;i<3;i++) {
        c[2]=0x5151+i;assert(nt_op(R23_CONNECT,c,11)==0 && rd(0,out,&chained[i],4) && chained[i] && chained[i]!=object && r23_object==chained[i]);
    }
    uint32_t again=0x77;assert(wr(0,out,&again,4) && nt_op(R23_CONNECT,c,11)==0xc000009au && rd(0,out,&again,4) && !again);
    assert(nt_op(R23_DISCONNECT,&chained[1],1)==0 && r23_released==chained[1] && !ndis_nt_allocation_at(&r,chained[1]));
    c[7]=1;c[8]=0;assert(nt_op(R23_CONNECT,c,11)==0 && r23_latched && !r23_shared);   /* Mode and ShareVector reach the owner */
    assert(rd(0,out,&chained[1],4) && nt_op(R23_DISCONNECT,&chained[1],1)==0);
    r23_refuse=true;assert(nt_op(R23_CONNECT,c,11)==NDIS_NT_INVALID && rd(0,out,&again,4) && !again);r23_refuse=false;
    c[7]=0;c[8]=1;c[2]=0x5150;
    assert(nt_op(R23_DISCONNECT,&chained[0],1)==0 && nt_op(R23_DISCONNECT,&chained[2],1)==0);
    r23_disconnects=0;
    assert(nt_op(R23_DISCONNECT,&object,1)==0 && r23_disconnects==1 && r23_released==object && !ndis_nt_allocation_at(&r,object));
    for(unsigned i=0;i<NDIS_NT_INTERRUPTS;i++) assert(!services.interrupt[i].live);
    /* Another vector, one processor, IRQL rules, FloatingSave. */
    uint32_t bad[6][2]={{4,0x3a},{9,0},{6,15},{10,1},{5,32},{7,2}};r23_connects=1;
    for(unsigned i=0;i<6;i++) {
        uint32_t x[11];memcpy(x,c,sizeof(x));x[bad[i][0]]=bad[i][1];if(bad[i][0]==5 && bad[i][1]==32) x[6]=32;
        assert(nt_op(R23_CONNECT,x,11)==NDIS_NT_INVALID && r23_connects==1);
    }
    /* A caller-supplied spin lock becomes ActualLock; a refused binding frees the object. */
    c[3]=lock;assert(nt_op(R23_CONNECT,c,11)==0 && rd(0,out,&object,4) && rd(0,object+0x1c,k,4) && pe_u32(k)==lock);
    assert(nt_op(R23_DISCONNECT,&object,1)==0);
    struct ndis_cm_assignment isa_lines={.count=2,.item={{.type=NDIS_CM_IRQ,.start=11,.length=1},
        {.type=NDIS_CM_IRQ,.start=12,.length=1}}};
    services.isa_resources=&isa_lines;c[4]=0x3c;c[5]=15;c[6]=16;
    assert(nt_op(R23_CONNECT,c,11)==0 && rd(0,out,&object,4) && rd(0,object+0x24,k,8));
    assert(pe_u32(k)==0x3c && k[4]==15 && k[5]==16);
    assert(nt_op(R23_DISCONNECT,&object,1)==0);
    c[4]=0x3d;c[5]=c[6]=14;assert(nt_op(R23_CONNECT,c,11)==NDIS_NT_INVALID);
    services.isa_resources=NULL;c[4]=0x3b;c[5]=c[6]=16;
    r23_refuse=true;unsigned before=r.allocation_count;assert(nt_op(R23_CONNECT,c,11)==NDIS_NT_INVALID && r.allocation_count==before);
    r23_refuse=false;services.connect=0;assert(nt_op(R23_CONNECT,c,11)==NDIS_NT_INVALID);services.connect=r23_connect;
    assert(ndis_host_live(&h));
    /* IoGetDmaAdapter (NVNRM.SYS's description: master, scatter/gather, 32-bit, PCIBus, 64 KiB). */
    uint8_t d[40]={0};d[4]=1;d[5]=1;d[8]=1;pe_put32(d+20,5);pe_put32(d+24,2);pe_put32(d+28,5);pe_put32(d+32,0x10000);
    uint32_t desc=ndis_nt_pool(&r,0,40,3),count=ndis_nt_pool(&r,0,4,4),registers=0x11;assert(wr(0,desc,d,40) && wr(0,count,&registers,4));
    uint32_t g[3]={r21_pdo,desc,count};uint32_t adapter=(uint32_t)nt_op(R23_GET_DMA,g,3);
    assert(adapter && rd(0,count,&registers,4) && registers==17);
    uint32_t record[4],table[13];
    assert(rd(0,adapter,record,16) && (record[0]&0xffff)==1 && record[0]>>16==16 && rd(0,record[1],table,52) && table[0]==0x34);
    static const unsigned member[12]={R23_PUT_DMA,R23_ALLOC_COMMON,R23_FREE_COMMON,R23_ALLOC_CHANNEL,R23_FLUSH,R23_FREE_CHANNEL,
                                      R23_FREE_MAP,R23_MAP_TRANSFER,R23_ALIGNMENT,R23_COUNTER,R23_GET_SG,R23_PUT_SG};
    for(unsigned i=0;i<12;i++) assert(table[1+i]==0x500000+member[i]*32);
    /* Not the PCI PDO, a slave description, version 3: NULL. */
    g[0]=r21_fdo;assert(nt_op(R23_GET_DMA,g,3)==0);g[0]=r21_pdo;
    d[4]=0;assert(wr(0,desc,d,40) && nt_op(R23_GET_DMA,g,3)==0);d[4]=1;
    pe_put32(d,3);assert(wr(0,desc,d,40) && nt_op(R23_GET_DMA,g,3)==0);pe_put32(d,0);assert(wr(0,desc,d,40));
    /* Common buffer: page-aligned pool, the physical address reported, freed. */
    uint32_t logical=ndis_nt_pool(&r,0,8,5),ac[4]={adapter,0x1040,logical,1},phys[2],expect;
    uint32_t va=(uint32_t)nt_op(R23_ALLOC_COMMON,ac,4);
    assert(va && !(va&4095) && rd(0,logical,phys,8) && !phys[1] && ndis_nt_pool_physical(&r,va,0x1040,&expect,NULL) && phys[0]==expect);
    uint32_t fc[6]={adapter,0x1040,phys[0],0,va,1};assert(nt_op(R23_FREE_COMMON,fc,6)==0 && !ndis_nt_allocation_at(&r,va));
    /* IoMapTransfer (MapRegisterBase NULL), flush, map registers, alignment, counter. */
    uint32_t buffer=ndis_nt_pool(&r,0,6000,6),length=ndis_nt_pool(&r,0,4,7),n=6000;assert(wr(0,length,&n,4));
    uint32_t mt[6]={adapter,0x5000,0,buffer+16,length,1};uint64_t pa=nt_op(R23_MAP_TRANSFER,mt,6);
    assert(ndis_nt_pool_physical(&r,buffer+16,1,&expect,NULL) && (uint32_t)pa==expect && rd(0,length,&n,4) && n==6000);
    uint32_t fl[6]={adapter,0x5000,0,buffer,100,1};assert(nt_op(R23_FLUSH,fl,6)==1);
    uint32_t fm[3]={adapter,0,1};assert(nt_op(R23_FREE_MAP,fm,3)==0);
    assert(nt_op(R23_ALIGNMENT,&adapter,1)==1 && nt_op(R23_COUNTER,&adapter,1)==0);
    /* AllocateAdapterChannel: ExecutionRoutine(DeviceObject, CurrentIrp, NULL, Context); KeepObject holds the channel. */
    uint32_t aa[5]={adapter,r21_pdo,17,0x100000+DPC,0xabc},call[8];
    assert(r23_loop0(R23_ALLOC_CHANNEL,aa,5)==(uint64_t)4<<32);r23_call(call);
    assert(call[0]==1 && call[1]==0x100000+DPC && call[2]==r21_pdo && call[3]==0 && call[4]==0 && call[5]==0xabc);
    assert(r23_loop1(R23_ALLOC_CHANNEL,1,1)==0 && services.dma[0].channel);
    assert(r23_loop0(R23_ALLOC_CHANNEL,aa,5)==0xc000009au);                  /* held */
    assert(nt_op(R23_FREE_CHANNEL,&adapter,1)==0 && !services.dma[0].channel);
    assert(r23_loop0(R23_ALLOC_CHANNEL,aa,5)>>32 && r23_loop1(R23_ALLOC_CHANNEL,2,1)==0 && !services.dma[0].channel); /* DeallocateObject */
    aa[2]=18;assert(r23_loop0(R23_ALLOC_CHANNEL,aa,5)==0xc000009au);aa[2]=17; /* more map registers than the channel has */
    /* GetScatterGatherList: the list in host pool, ExecutionRoutine(DeviceObject, CurrentIrp, List, Context). */
    uint32_t gs[8]={adapter,r21_pdo,0x5000,buffer+16,5000,0x100000+DPC,0xdef,1};
    assert(r23_loop0(R23_GET_SG,gs,8)==(uint64_t)4<<32);r23_call(call);
    assert(call[0]==1 && call[1]==0x100000+DPC && call[2]==r21_pdo && !call[3] && call[4] && call[5]==0xdef);
    uint32_t list=call[4],head[2],element[4],total=0;assert(rd(0,list,head,8) && head[0]>=1 && head[0]<=3);
    for(unsigned i=0;i<head[0];i++) { assert(rd(0,list+8+i*16,element,16) && !element[1]);total+=element[2]; }
    assert(total==5000 && rd(0,list+8,element,16) && element[0]==expect);
    assert(r23_loop1(R23_GET_SG,0,1)==0);
    uint32_t ps[3]={adapter,list,1};assert(nt_op(R23_PUT_SG,ps,3)==0 && !ndis_nt_allocation_at(&r,list));
    gs[4]=17*4096;assert(r23_loop0(R23_GET_SG,gs,8)==0xc000009au);           /* more pages than map registers */
    /* Four adapters per host; HalPutDmaAdapter releases one. */
    uint32_t extra[3];for(unsigned i=0;i<3;i++) { extra[i]=(uint32_t)nt_op(R23_GET_DMA,g,3);assert(extra[i]); }
    assert(nt_op(R23_GET_DMA,g,3)==0 && nt_op(R23_PUT_DMA,&extra[2],1)==0 && nt_op(R23_GET_DMA,g,3));
    assert(nt_op(R23_PUT_DMA,&adapter,1)==0 && !ndis_nt_allocation_at(&r,adapter));
    assert(ndis_host_live(&h));
    /* Contained faults. */
    for(unsigned bad=0;bad<12;bad++) {
        r21_setup();services.connect=r23_connect;services.irq_line=11;r23_refuse=false;
        out=ndis_nt_pool(&r,0,64,1);desc=ndis_nt_pool(&r,0,40,3);count=ndis_nt_pool(&r,0,4,4);
        assert(wr(0,desc,d,40));g[0]=r21_pdo;g[1]=desc;g[2]=count;c[0]=out;c[3]=0;
        adapter=(uint32_t)nt_op(R23_GET_DMA,g,3);assert(adapter);
        if(bad==0) { h.irql=2;(void)nt_op(R23_CONNECT,c,11); }                         /* IoConnectInterrupt above PASSIVE */
        if(bad==1) { uint32_t x[11];memcpy(x,c,sizeof(x));x[1]=0x7000;(void)nt_op(R23_CONNECT,x,11); } /* routine outside the image */
        if(bad==2) { uint32_t x=0x1234;(void)nt_op(R23_DISCONNECT,&x,1); }             /* not an interrupt object */
        if(bad==3) { uint32_t x=0x1234;(void)nt_op(R23_ALIGNMENT,&x,1); }              /* not an adapter */
        if(bad==4) { uint32_t x[6]={adapter,0x5000,1,0,0,1};(void)nt_op(R23_FLUSH,x,6); } /* map registers never given */
        if(bad==5) (void)nt_op(R23_FREE_CHANNEL,&adapter,1);                           /* channel not held */
        if(bad==6) { uint32_t x[6]={adapter,0x5000,0,0x7000,0,0},l=ndis_nt_pool(&r,0,4,9),m=16;assert(wr(0,l,&m,4));x[4]=l;
                     (void)nt_op(R23_MAP_TRANSFER,x,6); }                              /* memory outside the pool */
        if(bad==7) (void)r23_loop1(R23_ALLOC_CHANNEL,1,1);                             /* resumption without a call */
        if(bad==8) { uint32_t x[5]={adapter,r21_pdo,1,0x100000+DPC,0};assert(r23_loop0(R23_ALLOC_CHANNEL,x,5)>>32);
                     (void)r23_loop1(R23_ALLOC_CHANNEL,7,1); }                         /* not an IO_ALLOCATION_ACTION */
        if(bad==9) { uint32_t x[3]={adapter,0x1234,1};(void)nt_op(R23_PUT_SG,x,3); }  /* not a list it lent */
        if(bad==10) { uint32_t x[6]={adapter,64,0,0,0x1234,1};(void)nt_op(R23_FREE_COMMON,x,6); } /* not a common buffer */
        if(bad==11) { uint32_t x[5]={adapter,r21_pdo,1,0x7000,0};(void)r23_loop0(R23_ALLOC_CHANNEL,x,5); } /* routine outside the image */
        assert(!ndis_host_live(&h));(*faults)++;
    }
}
static void round23_registry(unsigned *faults)
{
    r23_registry_setup();
    uint32_t buf=ndis_nt_pool(&r,0,2048,1),root,key,made,disposition,result,v[16];assert(buf);
    /* ZwCreateKey: existing keys open (2); one new level below an existing parent (1). */
    assert(r23_create(buf,0,r23_root,0,&root,&disposition)==0 && root && disposition==2);
    char path[200];snprintf(path,sizeof(path),"%s\\Parameters",r23_root);
    assert(r23_create(buf,0,path,0,&key,&disposition)==0 && disposition==2);
    assert(r23_create(buf,root,"Fresh",0,&made,&disposition)==0 && made && disposition==1);
    uint32_t again;assert(reg_open(buf,root,"fresh",&again)==0 && again);
    assert(r23_create(buf,root,"Fresh",0,&again,&disposition)==0 && disposition==2);
    assert(r23_create(buf,root,"No\\Parent",0,&again,&disposition)==0xc0000034u && !again);
    assert(r23_create(buf,root,"Bad",0x100,&again,&disposition)==NDIS_NT_INVALID);   /* unknown option */
    snprintf(path,sizeof(path),"%sX",r23_root);assert(r23_create(buf,0,path,0,&again,&disposition)==0xc0000034u);
    /* ZwSetValueKey: stored under "service/<path>", read back first; strings in the code page. */
    uint32_t five=5;assert(r23_set(buf,made,"Count",NDP_DWORD,&five,4)==0 && written_count==1 && !strcmp(written[0].key,"service/Fresh"));
    assert(reg_query(buf,made,"count",2,64,&result)==0 && rd(0,buf+700,v,16) && v[1]==4 && v[2]==4 && v[3]==5);
    assert(created_live()==0);                                                   /* the value now holds the key */
    uint16_t hello[5]={'H','e','l','l','o'};assert(r23_set(buf,root,"Text",NDP_STRING,hello,10)==0);
    assert(reg_query(buf,root,"Text",2,64,&result)==0 && rd(0,buf+700,v,12) && v[1]==1 && v[2]==12);
    uint16_t back[6];assert(rd(0,buf+712,back,12) && back[0]=='H' && back[4]=='o' && !back[5]);
    uint16_t multi[3]={'a',0,'b'};assert(r23_set(buf,key,"Names",NDP_MULTI_STRING,multi,6)==0);
    unsigned w=0;while(!(written[w].live && !strcmp(written[w].name,"Names"))) w++;
    assert(written[w].bytes==5 && !memcmp(written[w].data,"a\0b\0\0",5));
    uint16_t outside[2]={0x0100,0};assert(r23_set(buf,root,"Wide",NDP_STRING,outside,4)==NDIS_NT_INVALID);
    assert(r23_set(buf,root,"Odd",NDP_STRING,hello,3)==NDIS_NT_INVALID);
    uint32_t sv[6]={0x7777,buf+592,0,4,buf+800,4};assert(nt_op(R23_SET_VALUE,sv,6)==0xc0000008u);
    /* RtlQueryRegistryValues, DIRECT entries (NVNRM.SYS's form) relative to SERVICES. */
    uint32_t table=ndis_nt_pool(&r,0,28*8,2),dw=ndis_nt_pool(&r,0,16,3),ustr=ndis_nt_pool(&r,0,8,4),def=ndis_nt_pool(&r,0,4,5);
    uint32_t dval=0x99;assert(wr(0,def,&dval,4));
    uint32_t t[8][7]={{0,0x20,r23_wide("MaxDevices"),dw,0,0,0},{0,0x20,r23_wide("Text"),ustr,0,0,0},
                      {0,0x20,r23_wide("Missing"),dw+4,4,def,4},{0,0,0,0,0,0,0}};
    struct ndis_nt_string empty={0,0,0};assert(wr(0,table,t,sizeof(t)) && wr(0,ustr,&empty,8));
    uint32_t q[5]={1,r23_wide("NVNETBUS"),table,0,0};
    assert(r23_loop0(R23_QUERY,q,5)==0 && rd(0,dw,v,8) && v[0]==8 && v[1]==0x99);
    struct ndis_nt_string got;assert(rd(0,ustr,&got,8) && got.length==10 && got.maximum==12 && got.buffer && r23_wide_at(got.buffer,"Hello"));
    /* A caller buffer too small: STATUS_BUFFER_TOO_SMALL. A REQUIRED missing value: NOT_FOUND. */
    struct ndis_nt_string small={0,4,ndis_nt_pool(&r,0,4,6)};assert(wr(0,ustr,&small,8));
    assert(r23_loop0(R23_QUERY,q,5)==NT_BUFFER_TOO_SMALL_T);
    t[0][1]=0x24;t[0][2]=r23_wide("Nothing");t[1][0]=t[1][1]=0;assert(wr(0,table,t,sizeof(t)));
    assert(r23_loop0(R23_QUERY,q,5)==0xc0000034u);
    /* ABSOLUTE and HANDLE forms; SUBKEY then TOPKEY; REG_MULTI_SZ into successive strings; binary with a negative length. */
    uint32_t strs=ndis_nt_pool(&r,0,16,7),bin=ndis_nt_pool(&r,0,8,8);
    struct ndis_nt_string two[2]={{0,0,0},{0,0,0}};assert(wr(0,strs,two,16));
    int32_t negative=-8;assert(wr(0,bin,&negative,4));
    uint32_t t2[7][7]={{0,0x01,r23_wide("Parameters"),0,0,0,0},{0,0x20,r23_wide("Speed"),dw,0,0,0},{0,0x20,r23_wide("Blob"),bin,0,0,0},
                       {0,0x01,r23_wide("Parameters\\Deep"),0,0,0,0},{0,0x20,r23_wide("List"),strs,0,0,0},
                       {0,0x22,r23_wide("MaxDevices"),dw+4,0,0,0},{0,0,0,0,0,0,0}};
    assert(wr(0,table,t2,sizeof(t2)));
    q[0]=0;q[1]=r23_wide(r23_root);assert(r23_loop0(R23_QUERY,q,5)==0 && rd(0,dw,v,8) && v[0]==10 && v[1]==8);
    uint8_t blob[8];assert(rd(0,bin,blob,8) && !memcmp(blob,"\1\2\3\4\5\6",6));
    assert(rd(0,strs,two,16) && two[0].length==2 && r23_wide_at(two[0].buffer,"a") && two[1].length==2 && r23_wide_at(two[1].buffer,"b"));
    q[0]=0x40000000u;q[1]=root;assert(wr(0,strs,(struct ndis_nt_string[2]){{0,0,0},{0,0,0}},16) && r23_loop0(R23_QUERY,q,5)==0);
    q[0]=2;assert(r23_loop0(R23_QUERY,q,5)==0xc0000034u);q[0]=6;assert(r23_loop0(R23_QUERY,q,5)==NDIS_NT_INVALID);
    q[0]=1;q[1]=r23_wide("Other");assert(r23_loop0(R23_QUERY,q,5)==0xc0000034u);
    t2[1][2]=0;assert(wr(0,table,t2,sizeof(t2)));q[0]=0x40000000u;q[1]=root;
    assert(r23_loop0(R23_QUERY,q,5)==NDIS_NT_INVALID);                             /* DIRECT without a name */
    /* QueryRoutine entries: one call per value (name and data in pool), NOVALUE, enumeration, a failing routine. */
    uint32_t t3[4][7]={{0x100000+DPC,0,r23_wide("MaxDevices"),0x4444,0,0,0},{0x100000+DPC,0x08,0,0x5555,0,0,0},
                       {0x100000+DPC,0,0,0x6666,0,0,0},{0,0,0,0,0,0,0}};
    assert(wr(0,table,t3,sizeof(t3)));q[3]=0x1234;uint32_t call[8];
    assert(r23_loop0(R23_QUERY,q,5)==(uint64_t)6<<32);r23_call(call);
    assert(call[0]==1 && call[1]==0x100000+DPC && r23_wide_at(call[2],"MaxDevices") && call[3]==4 && call[5]==4 && call[6]==0x1234 && call[7]==0x4444);
    assert(rd(0,call[4],v,4) && v[0]==8);
    uint32_t block=call[2];
    assert(r23_loop1(R23_QUERY,0,1)==(uint64_t)6<<32 && !ndis_nt_allocation_at(&r,block));r23_call(call);
    assert(!call[2] && call[3]==0 && !call[4] && !call[5] && call[7]==0x5555);    /* NOVALUE */
    unsigned values=0;uint64_t step=r23_loop1(R23_QUERY,0,1);
    while(step>>32) { r23_call(call);assert(call[7]==0x6666);values++;step=r23_loop1(R23_QUERY,0,1); }
    assert(step==0 && values==2);                                                /* MaxDevices, Text (written over the package's) */
    assert(r23_loop0(R23_QUERY,q,5)>>32 && r23_loop1(R23_QUERY,0xc0000001u,1)==0xc0000001u && !services.query[0].live);
    assert(ndis_host_live(&h));
    for(unsigned bad=0;bad<4;bad++) {
        r23_registry_setup();buf=ndis_nt_pool(&r,0,2048,1);
        assert(r23_create(buf,0,r23_root,0,&root,&disposition)==0);
        table=ndis_nt_pool(&r,0,28*2,2);
        if(bad==0) (void)r23_loop1(R23_QUERY,0,1);                                      /* resumption without a call */
        if(bad==1) { uint32_t x[5]={0,0x7000,0,0,0};(void)r23_loop0(R23_QUERY,x,5); }   /* unreadable path */
        if(bad==2) { uint32_t x[5]={0x40000000u,root,0x7000,0,0};(void)r23_loop0(R23_QUERY,x,5); } /* unreadable table */
        if(bad==3) { h.irql=2;(void)r23_set(buf,root,"X",4,&five,4); }                  /* ZwSetValueKey above PASSIVE */
        assert(!ndis_host_live(&h));(*faults)++;
    }
    written_reset();
}
/* fx-ndis round 24 (lead decision 1): volatile keys and the default value
 * through ZwCreateKey/ZwSetValueKey; the store's volatile set modelled as
 * native_ndis.c keeps it (boot lifetime). */
static char r24_volatile[4][136];static unsigned r24_volatiles;static bool r24_full;
static bool ciuki_ndis_ansi_prefix_r24(const char *a,const char *b,size_t n)
{ char x[136];if(n>=sizeof(x)) return false;memcpy(x,a,n);x[n]=0;return ciuki_ndis_ansi_compare(x,b,0); }
static bool r24_under(const char *key,const char *base)
{ size_t n=strlen(base);return strlen(key)>=n && ciuki_ndis_ansi_prefix_r24(key,base,n) && (!key[n] || key[n]=='\\'); }
static int r24_config_key(void *ctx,const char *key,unsigned op)
{
    (void)ctx;
    for(unsigned i=0;i<r24_volatiles;i++) {
        if(op==NDIS_CONFIG_KEY_EXISTS && r24_under(r24_volatile[i],key)) return 1;
        if(op!=NDIS_CONFIG_KEY_EXISTS && r24_under(key,r24_volatile[i])) return 1;
    }
    if(op!=NDIS_CONFIG_KEY_MARK || r24_full || r24_volatiles==4) return 0;
    strcpy(r24_volatile[r24_volatiles++],key);return 1;
}
static void round24_registry(void)
{
    r23_registry_setup();services.config_key=r24_config_key;r24_volatiles=0;r24_full=false;
    uint32_t buf=ndis_nt_pool(&r,0,2048,1),root,vol,child,again,disposition,result,v[8];assert(buf);
    assert(r23_create(buf,0,r23_root,0,&root,&disposition)==0);
    /* REG_OPTION_VOLATILE: the store records the key; children must be volatile too. */
    assert(r23_create(buf,root,"Vol",1,&vol,&disposition)==0 && disposition==1 && r24_volatiles==1 && !strcmp(r24_volatile[0],"service/Vol"));
    assert(r23_create(buf,root,"Vol\\Child",0,&again,&disposition)==0xc0000181u && !again);    /* STATUS_CHILD_MUST_BE_VOLATILE */
    assert(r23_create(buf,root,"Vol\\Child",1,&child,&disposition)==0 && disposition==1 && r24_volatiles==1); /* covered by its parent */
    assert(r23_create(buf,root,"Vol",0,&again,&disposition)==0 && disposition==2 && r24_volatiles==1); /* existing: the option is ignored */
    assert(r23_create(buf,root,"Durable",1,&again,&disposition)==0);r24_volatiles--;          /* (forget it again) */
    uint32_t seven=7;assert(r23_set(buf,child,"Live",NDP_DWORD,&seven,4)==0 && !strcmp(written[0].key,"service/Vol\\Child"));
    /* A host restart in the same boot: created keys are gone, volatile keys remain (boot lifetime). */
    for(unsigned i=0;i<NDIS_NT_CREATED_KEYS;i++) services.created[i].live=false;
    assert(reg_open(buf,root,"VOL",&again)==0 && again);
    r24_full=true;assert(r23_create(buf,root,"Vol2",1,&again,&disposition)==0xc000009au && !again);r24_full=false;
    /* The unnamed default value: an empty name, or one of NUL units only, written and read back. */
    uint32_t five=5;assert(r23_set(buf,root,"",NDP_DWORD,&five,4)==0);
    unsigned w=0;while(!(written[w].live && !strcmp(written[w].key,"service/") && !written[w].name[0])) w++;
    assert(reg_query(buf,root,"",2,64,&result)==0 && rd(0,buf+700,v,16) && v[1]==4 && v[2]==4 && v[3]==5);
    uint16_t nul_name[3]={'X',0,0};struct ndis_nt_string name={6,6,buf+600};
    assert(wr(0,buf+592,&name,8) && wr(0,buf+600,nul_name,6) && wr(0,buf+800,&seven,4));
    uint32_t sv[6]={root,buf+592,0,NDP_DWORD,buf+800,4};assert(nt_op(R23_SET_VALUE,sv,6)==0);
    assert(reg_query(buf,root,"X",2,64,&result)==0 && rd(0,buf+700,v,16) && v[3]==7);         /* trailing NULs dropped */
    uint16_t zero_name[2]={0,0};name.length=name.maximum=4;assert(wr(0,buf+592,&name,8) && wr(0,buf+600,zero_name,4));
    five=6;assert(wr(0,buf+800,&five,4) && nt_op(R23_SET_VALUE,sv,6)==0);
    assert(reg_query(buf,root,"",2,64,&result)==0 && rd(0,buf+700,v,16) && v[3]==6);         /* the default again */
    /* Without the optional store hook a volatile key cannot be kept: STATUS_INSUFFICIENT_RESOURCES. */
    services.config_key=0;assert(r23_create(buf,root,"Plain",1,&again,&disposition)==0xc000009au);
    assert(ndis_host_live(&h));written_reset();
    puts("PASS NT round 24 registry: REG_OPTION_VOLATILE keys (boot lifetime, CHILD_MUST_BE_VOLATILE, existing keys), default value (empty or NUL-only names)");
}
/* fx-ndis round 23: nvnetbus.sys's group, operations 175-194. */
enum { R23_CREATE_DEVICE=175,R23_DELETE_DEVICE,R23_ATTACH,R23_DETACH,R23_ATTACHED_REF,R23_REGISTER_IF,R23_IF_STATE,
       R23_INVALIDATE,R23_PO_CALL,R23_PO_START=186,R23_PO_SET,R23_PO_REQUEST,R23_PROBE=191,R23_UNLOCK,R23_SWPRINTF };
static uint8_t full_config[256];
static unsigned full_pci(void *ctx,bool write,unsigned offset,void *data,unsigned bytes)
{ (void)ctx;assert(!write && offset+bytes<=256);memcpy(data,full_config+offset,bytes);return bytes; }
static uint32_t r23_driver(void)
{
    uint32_t driver=ndis_nt_pool(&r,0,0xa8,0x44);uint8_t d[0xa8]={0};pe_put16(d,4);pe_put16(d+2,0xa8);
    for(unsigned major=0;major<28;major++) pe_put32(d+0x38+major*4,0x100000+DPC);
    assert(driver && wr(0,driver,d,sizeof(d)) && ndis_nt_driver_object(&services,driver));return driver;
}
static uint32_t r23_device(uint32_t driver,uint32_t extension,uint32_t name,uint32_t type,uint32_t exclusive)
{
    uint32_t out=ndis_nt_pool(&r,0,4,0x45),a[7]={driver,extension,name,type,0,exclusive,out},device;
    assert(nt_op(R23_CREATE_DEVICE,a,7)==0 && rd(0,out,&device,4) && device);return device;
}
static bool r24_pnp_fail;
static int r24_pnp(void *ctx,char *parent,unsigned pcap,uint8_t *level,char *instance,unsigned icap)
{
    (void)ctx;if(r24_pnp_fail) return 0;
    snprintf(parent,pcap,"PCI\\VEN_8086&DEV_244E&SUBSYS_00000000&REV_81\\3&609b8881&F0");*level=4;
    snprintf(instance,icap,"00F0");return 1;
}
static void round23_bus(unsigned *faults)
{
    r21_setup();uint32_t zero=0,count;assert(wr(0,r21_pdo+0x10,&zero,4));   /* a bus-driver host: nothing on the PCI PDO */
    uint32_t driver=r23_driver();uint8_t o[0xb8],x[0x2c];
    /* IoCreateDevice: the FDO (extension 0x40), then a named child. */
    uint32_t fdo=r23_device(driver,0x40,0,0x2a,0);
    assert(rd(0,fdo,o,0xb8) && pe_u16(o)==3 && pe_u16(o+2)==0xb8+0x40 && pe_u32(o+8)==driver && !pe_u32(o+0xc) &&
           pe_u32(o+0x1c)==0x80 && pe_u32(o+0x28)==fdo+0xb8 && pe_u32(o+0x2c)==0x2a && o[0x30]==1 && o[0x9c]==1 &&
           pe_u32(o+0xa0)==1 && pe_u32(o+0xb0)==fdo+0xb8+0x40);
    assert(rd(0,fdo+0xb8+0x40,x,0x2c) && pe_u16(x)==13 && pe_u32(x+4)==fdo && rd(0,driver+4,&count,4) && count==fdo);
    uint32_t child=r23_device(driver,0,r23_wide("\\Device\\NVNET_DEV0000"),0x17,1);
    assert(rd(0,child,o,0xb8) && pe_u32(o+0xc)==fdo && pe_u32(o+0x1c)==0xc8 && !pe_u32(o+0x28) && rd(0,driver+4,&count,4) && count==child);
    /* IoAttachDeviceToDeviceStack on the PCI PDO; IoGetAttachedDeviceReference; ObfDereferenceObject. */
    uint32_t a2[2]={fdo,r21_pdo};assert(nt_op(R23_ATTACH,a2,2)==r21_pdo && rd(0,r21_pdo+0x10,&count,4) && count==fdo);
    assert(rd(0,fdo,o,0xb8) && o[0x30]==2 && rd(0,fdo+0xb8+0x40+0x18,&count,4) && count==r21_pdo);
    assert(nt_op(R23_ATTACHED_REF,&r21_pdo,1)==fdo && rd(0,fdo+4,&count,4) && count==1);
    assert(nt_op(46,&fdo,1)==0 && rd(0,fdo+4,&count,4) && count==0);
    /* IofCallDriver into the FDO's driver: its MajorFunction with (DeviceObject, Irp); it forwards
     * to the PDO (START succeeds); its NTSTATUS is IofCallDriver's result. */
    uint32_t sizes[2]={2,0},irp=(uint32_t)nt_op(112,sizes,2),call[8];assert(irp);
    uint8_t three=3,major=0x1b,start=0;uint32_t loc2=irp+0x70+0x24;
    assert(wr(0,loc2,&major,1) && wr(0,loc2+1,&start,1) && wr(0,irp+0x23,&three,1));
    uint32_t top_of=irp+0x70+2*0x24;assert(wr(0,irp+0x60,&top_of,4));
    assert(r22_loop(OP_IRP_CALL,0,fdo,irp,call)==(uint64_t)2<<32);r23_call(call);
    assert(call[0]==irp && call[1]==0x100000+DPC && call[2]==fdo && call[3]==irp && services.dispatching[0].live);
    assert(wr(0,irp+0x70,&major,1) && wr(0,irp+0x71,&start,1));                 /* IoCopyCurrentIrpStackLocationToNext */
    uint32_t preset=0xc00000bbu;assert(wr(0,irp+0x18,&preset,4));
    assert(r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call)==0);                       /* START at the PCI PDO: success */
    assert(r22_loop(OP_IRP_CALL,1,0x1234,irp,call)==0x1234 && !services.dispatching[0].live);
    assert(nt_op(113,&irp,1)==0);
    /* QUERY_CAPABILITIES: the PCI power-management capability's D1/D2 and wake bits. */
    memset(full_config,0,sizeof(full_config));memcpy(full_config,pdo_config,64);full_config[6]|=0x10;full_config[0x34]=0x50;
    full_config[0x50]=1;pe_put16(full_config+0x52,0x0600u|0xc800u);services.pci=full_pci;
    uint32_t caps=ndis_nt_pool(&r,0,0x40,0x46),event=ndis_nt_pool(&r,0,16,0x47),iosb=ndis_nt_pool(&r,0,8,0x48),ev[3]={event,0,0};
    uint8_t cap[0x40]={0};pe_put16(cap,0x40);pe_put16(cap+2,1);assert(wr(0,caps,cap,0x40) && nt_op(OP_KE_INITIALIZE_EVENT,ev,3)==0);
    uint8_t one=1;assert(wr(0,r21_pdo+0x30,&one,1));
    irp=irp_build(r21_pdo,0x1b,event,iosb);irp_next(irp,0x09,caps,0,0,0,0,0);uint32_t c2[2]={r21_pdo,irp};
    assert(wr(0,irp+0x18,&preset,4) && call_driver(c2)==0 && rd(0,caps,cap,0x40));
    assert((pe_u32(cap+4)&3u)==3 && (pe_u32(cap+4)&0x1e000u)==0x12000u && pe_u32(cap+8)==(3u<<16|1) && pe_u32(cap+0xc)==3 &&
           pe_u32(cap+0x14)==1 && pe_u32(cap+0x18)==4 && pe_u32(cap+0x28)==4);
    services.pci=irp_pci;uint8_t two=2;assert(wr(0,r21_pdo+0x30,&two,1)==1 || 1);assert(wr(0,r21_pdo+0x30,&one,1));
    /* PoRequestPowerIrp(PDO, SET_POWER, D3): sent to the stack's top (the FDO); its driver passes it
     * down with PoCallDriver; the PDO succeeds; CompletionFunction(DeviceObject, Minor, State, Context,
     * &IoStatus) runs; the IRP is freed; STATUS_PENDING. */
    uint32_t out=ndis_nt_pool(&r,0,4,0x49),pr[6]={r21_pdo,2,4,0x100000+DPC,0x7788,out};
    assert(r23_loop0(R23_PO_REQUEST,pr,6)==(uint64_t)2<<32);r23_call(call);
    uint32_t pirp;assert(rd(0,out,&pirp,4) && call[0]==pirp && call[1]==0x100000+DPC && call[2]==fdo && call[3]==pirp);
    uint8_t ph[0x70];assert(rd(0,pirp,ph,0x70) && ph[0x22]==4 && ph[0x23]==2 && pe_u32(ph+0x18)==0xc00000bbu && rd(0,fdo+4,&count,4) && count==1);
    uint8_t rec[0x24];assert(rd(0,pirp+0x70+2*0x24,rec,0x24) && pe_u32(rec+4)==r21_pdo && pe_u32(rec+8)==2 && pe_u32(rec+0xc)==4 &&
                             pe_u32(rec+0x10)==0x7788 && pe_u32(rec+0x14)==fdo);
    assert(rd(0,pirp+0x70+0x24,rec,0x24) && rec[0]==0x16 && rec[1]==2 && pe_u32(rec+8)==1 && pe_u32(rec+0xc)==4);
    assert(nt_op(R23_PO_START,&pirp,1)==0);
    uint8_t pmajor[2]={0x16,2};assert(wr(0,pirp+0x70,pmajor,2));
    uint32_t pc[2]={r21_pdo,pirp};assert(r23_loop0(R23_PO_CALL,pc,2)==(uint64_t)5<<32);r23_call(call);
    assert(call[0]==pirp && call[1]==0x100000+DPC && call[2]==r21_pdo && call[3]==2 && call[4]==4 && call[5]==0x7788 && call[6]==pirp+0x18);
    assert(r23_loop1(R23_PO_CALL,0,pirp)==0 && !ndis_nt_allocation_at(&r,pirp) && rd(0,fdo+4,&count,4) && count==0);
    assert(r23_loop1(R23_PO_REQUEST,0,pirp)==NDIS_NT_PENDING);                 /* the FDO's dispatch returned */
    pr[1]=7;assert(r23_loop0(R23_PO_REQUEST,pr,6)==0xc00000f0u);pr[1]=2;
    /* With nothing attached the PCI PDO completes it inside the call. */
    assert(wr(0,r21_pdo+0x10,&zero,4));pr[0]=r21_pdo;
    assert(r23_loop0(R23_PO_REQUEST,pr,6)==(uint64_t)5<<32);r23_call(call);assert(call[2]==r21_pdo);
    assert(r23_loop1(R23_PO_REQUEST,0,call[0])==NDIS_NT_PENDING && !ndis_nt_allocation_at(&r,call[0]));
    pr[3]=0;assert(r23_loop0(R23_PO_REQUEST,pr,6)==NDIS_NT_PENDING);         /* no CompletionFunction */
    assert(nt_op(R23_ATTACH,a2,2)==r21_pdo);
    /* PoSetPowerState returns the previous state. */
    uint32_t ps[3]={fdo,1,4};assert(nt_op(R23_PO_SET,ps,3)==1 && nt_op(R23_PO_SET,ps,3)==4);
    ps[1]=0;ps[2]=5;assert(nt_op(R23_PO_SET,ps,3)==1);
    /* Device interfaces on the PDO; IoInvalidateDeviceRelations. */
    static const uint8_t guid[16]={0xbe,0x09,0x3e,0x1a,0x45,0x1e,0x4b,0x49,0x91,0x74,0xd7,0x38,0x5b,0x45,0xbb,0xf5};
    uint32_t g=ndis_nt_pool(&r,0,16,0x4a),str=ndis_nt_pool(&r,0,8,0x4b);assert(wr(0,g,guid,16));
    uint32_t ri[4]={r21_pdo,g,0,str};assert(nt_op(R23_REGISTER_IF,ri,4)==0);
    struct ndis_nt_string link;assert(rd(0,str,&link,8) &&
        r23_wide_at(link.buffer,"\\??\\PCI#VEN_10EC&DEV_8139&SUBSYS_813910EC&REV_10#3&609b8881&19#{1a3e09be-1e45-494b-9174-d7385b45bbf5}")); /* round 24: Level&crc32(ACPI\PNP0A03\0)&devfn */
    uint32_t again=ndis_nt_pool(&r,0,8,0x4c);ri[3]=again;assert(nt_op(R23_REGISTER_IF,ri,4)==0);
    struct ndis_nt_string link2;assert(rd(0,again,&link2,8) && link2.length==link.length && link2.buffer!=link.buffer);
    /* Round 24 (lead decision 4): below a bridge, the parent is the bridge's devnode and the instance id
     * carries every device/function up to the root bus (ReactOS pcix PciQueryId, IopGetParentIdPrefix). */
    static const uint8_t guid2[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    assert(wr(0,g,guid2,16));services.pnp_instance=r24_pnp;ri[3]=again;assert(nt_op(R23_REGISTER_IF,ri,4)==0);
    assert(rd(0,again,&link2,8) && r23_wide_at(link2.buffer,
        "\\??\\PCI#VEN_10EC&DEV_8139&SUBSYS_813910EC&REV_10#4&90bbf7c0&00F0#{04030201-0605-0807-090a-0b0c0d0e0f10}"));
    struct ndis_isa_identity isa={.origin=NDIS_ISA_PNP,.device_id="ISAPNP\\AWL4800",.instance="12345678"};
    services.isa=&isa;services.pci=NULL;ri[3]=again;
    assert(nt_op(R23_REGISTER_IF,ri,4)==0 && rd(0,again,&link2,8) && r23_wide_at(link2.buffer,
        "\\??\\ISAPNP#AWL4800#12345678#{04030201-0605-0807-090a-0b0c0d0e0f10}"));
    isa.origin=NDIS_ISA_ROOT;strcpy(isa.device_id,"ROOT\\NET\\0003");strcpy(isa.instance,"0003");
    assert(nt_op(R23_REGISTER_IF,ri,4)==0 && rd(0,again,&link2,8) && r23_wide_at(link2.buffer,
        "\\??\\ROOT#NET#0003#{04030201-0605-0807-090a-0b0c0d0e0f10}"));
    services.isa=NULL;services.pci=irp_pci;
    r24_pnp_fail=true;assert(nt_op(R23_REGISTER_IF,ri,4)==0xc000009au);r24_pnp_fail=false;
    services.pnp_instance=0;assert(wr(0,g,guid,16));
    ri[0]=fdo;assert(nt_op(R23_REGISTER_IF,ri,4)==0xc0000010u);
    uint32_t st[2]={str,1};assert(nt_op(R23_IF_STATE,st,2)==0 && services.interface[0].enabled);
    st[1]=0;assert(nt_op(R23_IF_STATE,st,2)==0 && !services.interface[0].enabled);
    uint32_t other=ndis_nt_pool(&r,0,8,0x4d);struct ndis_nt_string bogus={4,4,r23_wide("ab")};assert(wr(0,other,&bogus,8));
    st[0]=other;assert(nt_op(R23_IF_STATE,st,2)==0xc0000034u);
    uint32_t iv[2]={r21_pdo,0};assert(nt_op(R23_INVALIDATE,iv,2)==0 && (services.relations&1u));
    /* MmProbeAndLockPages: the PFNs of a pool buffer; MmUnlockPages. */
    uint32_t buffer=ndis_nt_pool(&r,0,9000,0x4e)+100,mdl=ndis_nt_pool(&r,0,28+4*4,0x4f),pages=(((buffer&4095u)+5000u+4095u)>>12);
    uint32_t m[7]={0,(uint32_t)(28+pages*4),0,0,buffer&~4095u,5000,buffer&4095u};assert(wr(0,mdl,m,28));
    uint32_t pl[3]={mdl,0,1};assert(nt_op(R23_PROBE,pl,3)==0);
    for(uint32_t i=0;i<pages;i++) { uint32_t pfn,phys;assert(rd(0,mdl+28+i*4,&pfn,4) &&
        ndis_nt_pool_physical(&r,i?(buffer&~4095u)+i*4096u:buffer,1,&phys,NULL) && pfn==phys>>12); }
    uint16_t mf;assert(rd(0,mdl+6,&mf,2) && (mf&2) && nt_op(R23_UNLOCK,&mdl,1)==0 && rd(0,mdl+6,&mf,2) && !(mf&2));
    /* swprintf: wide format, %s wide and %S narrow (Microsoft), %04x, %02d; %ws wide. */
    uint32_t sw=ndis_nt_pool(&r,0,128,0x50),narrow=ndis_nt_pool(&r,0,8,0x51);assert(wr(0,narrow,"Net",4));
    uint32_t swa[7]={sw,r23_wide("{%s}\\NVNET_DEV%04x %S %02d %ws"),r23_wide("abc"),0x1f,narrow,7,r23_wide("x")};
    memcpy(memory+0xe800+8,swa+2,20);
    assert(nt_op(R23_SWPRINTF,swa,2)==28 && r23_wide_at(sw,"{abc}\\NVNET_DEV001f Net 07 x"));
    /* IoDetachDevice, IoDeleteDevice (deferred while referenced). */
    assert(nt_op(R23_DETACH,&r21_pdo,1)==0 && rd(0,r21_pdo+0x10,&count,4) && !count && rd(0,fdo+0xb8+0x40+0x18,&count,4) && !count);
    assert(nt_op(45,&child,1)==1 && nt_op(R23_DELETE_DEVICE,&child,1)==0 && ndis_nt_allocation_at(&r,child));
    assert(nt_op(46,&child,1)==0 && !ndis_nt_allocation_at(&r,child) && rd(0,driver+4,&count,4) && count==fdo);
    assert(nt_op(R23_DELETE_DEVICE,&fdo,1)==0 && !ndis_nt_allocation_at(&r,fdo) && rd(0,driver+4,&count,4) && !count);
    /* IoCancelIrp with a cancel routine: called with (current DeviceObject, Irp) under the cancel
     * lock, CancelIrql recorded, CancelRoutine cleared; the routine releases the lock; TRUE. */
    uint32_t s1[2]={1,0},cirp=(uint32_t)nt_op(112,s1,2),croutine=0x100000+DPC,cur=cirp+0x70,dev=0x5abc;uint8_t loc1=1;
    assert(cirp && wr(0,cirp+0x38,&croutine,4) && wr(0,cirp+0x23,&loc1,1) && wr(0,cirp+0x60,&cur,4) && wr(0,cur+0x14,&dev,4));
    assert(r21_cancel(cirp)==(uint64_t)2<<32);r23_call(call);
    uint8_t ch[0x70];assert(call[0]==cirp && call[1]==0x100000+DPC && call[2]==dev && call[3]==cirp && services.cancel_lock && h.irql==2 &&
                            rd(0,cirp,ch,0x70) && ch[0x24]==1 && ch[0x25]==0 && !pe_u32(ch+0x38));
    uint32_t cirql=0;assert(nt_op(110,&cirql,1)==0 && !services.cancel_lock && h.irql==0);  /* IoReleaseCancelSpinLock(CancelIrql) */
    assert(r23_loop1(195,0,cirp)==1);
    assert(r21_cancel(cirp)==0);                                               /* the routine was taken: FALSE */
    assert(nt_op(113,&cirp,1)==0);
    assert(ndis_host_live(&h));
    for(unsigned bad=0;bad<11;bad++) {
        r21_setup();assert(wr(0,r21_pdo+0x10,&zero,4));driver=r23_driver();fdo=r23_device(driver,0,0,0x2a,0);
        if(bad==0) { uint32_t y=ndis_nt_pool(&r,0,4,1),a7[7]={0x1234,0,0,0x2a,0,0,y};(void)nt_op(R23_CREATE_DEVICE,a7,7); } /* unknown driver */
        if(bad==1) { uint32_t y[2]={fdo,0x1234};(void)nt_op(R23_ATTACH,y,2); }          /* unknown target */
        if(bad==2) (void)nt_op(R23_DETACH,&r21_pdo,1);                                   /* nothing attached */
        if(bad==3) { assert(nt_op(R23_DELETE_DEVICE,&fdo,1)==0);(void)nt_op(R23_DELETE_DEVICE,&fdo,1); } /* deleted twice */
        if(bad==4) (void)nt_op(46,&fdo,1);                                               /* reference underflow */
        if(bad==5) { uint32_t md=ndis_nt_pool(&r,0,32,2),mm[7]={0,32,0,0,0,4,0};assert(wr(0,md,mm,28));(void)nt_op(R23_UNLOCK,&md,1); } /* not locked */
        if(bad==6) { uint32_t md=ndis_nt_pool(&r,0,32,2),mm[7]={0,32,0,0,0x7000,4,0};assert(wr(0,md,mm,28));
                     uint32_t y[3]={md,0,1};(void)nt_op(R23_PROBE,y,3); }               /* memory outside the pool */
        if(bad==7) { uint32_t s2[2]={2,0},ir=(uint32_t)nt_op(112,s2,2);uint32_t y[2]={r21_pdo,ir};(void)r23_loop0(R23_PO_CALL,y,2); } /* not a power IRP */
        if(bad==8) { uint32_t drv2;assert(rd(0,fdo+8,&drv2,4));uint32_t bogus_routine=0x7000;assert(wr(0,drv2+0x38+0x1b*4,&bogus_routine,4));
                     uint32_t s2[2]={2,0},ir=(uint32_t)nt_op(112,s2,2);uint8_t t3=3;uint32_t cur=ir+0x70+2*0x24;
                     assert(wr(0,ir+0x23,&t3,1) && wr(0,ir+0x60,&cur,4) && wr(0,ir+0x70+0x24,&major,1));
                     (void)r22_loop(OP_IRP_CALL,0,fdo,ir,call); }                       /* dispatch routine outside the image */
        if(bad==9) (void)r22_loop(OP_IRP_CALL,1,0,0x4444,call);                          /* a return nobody waits for */
        if(bad==10) { uint32_t s3[2]={1,0},ir=(uint32_t)nt_op(112,s3,2),ro=0x100000+DPC;uint8_t l1=1;uint32_t cu=ir+0x70;
                      assert(wr(0,ir+0x38,&ro,4) && wr(0,ir+0x23,&l1,1) && wr(0,ir+0x60,&cu,4));
                      assert(r21_cancel(ir)>>32);(void)r23_loop1(195,0,ir); }          /* the routine kept the cancel lock */
        assert(!ndis_host_live(&h));(*faults)++;
    }
}
/* fx-ndis round 25: the bus-driver host's PnP manager (bus.c) against a
 * driver emulated here through the host's own services: DriverEntry fills
 * MajorFunction[IRP_MJ_PNP] and AddDevice; AddDevice creates the FDO and
 * attaches it to the PCI PDO; START is passed down to the PDO; BusRelations
 * creates and references the child PDO; the child answers QUERY_ID and
 * QUERY_CAPABILITIES as nvnetbus's PDO does; REMOVE detaches and deletes. */
#define R25_ROUTINE (0x100000u+DPC)
#define OP_POOL_FREE_R26 60u                                        /* ExFreePool */
#define R25_GUID "{1a3e09be-1e45-494b-9174-d7385b45bbf5}"
static struct { uint32_t routine,args[2],token,status;unsigned argc;bool queued,done,refuse; } bq;
static struct ndis_bus bus;
static struct ndis_bus *rb=&bus;                                 /* round 26: the bus the emulated driver serves */
#define R26_UNLOAD (0x100000u+DPC+0x10u)
static struct { uint32_t driver,path,fdo,child,pended,raw,translated;unsigned starts,query_removes,removes,cancels,ids,caps;
                bool entry_fail,no_add,start_fail,pend,veto,hang,not_complete,bad_relations,bad_id,null_dispatch,never_complete;
                /* round 26: the child's answers (templates copied into fresh pool blocks per query), its START,
                 * FILTER replacing the list, the veneer left in MajorFunction[IRP_MJ_PNP]. */
                const uint8_t *boot,*requirements,*replacement;uint32_t boot_bytes,requirements_bytes,replacement_bytes;
                unsigned texts,bus_infos,resource_queries,filters,child_starts,invalid_calls;uint32_t child_start[2];
                bool child_start_fail,unset_dispatch,describe,unload,hang_unload;unsigned unloads;
                /* round 27: the post-start pass (the FDO forwards capabilities and device state to the PDO
                 * unless bus_state is set), the child's device state, its relations, a grandchild, and the
                 * location and device NDIS's forward gave the child's START. */
                unsigned fdo_posts,child_states,child_relations;uint32_t bus_state,child_state,start_device;
                uint8_t start_location,start_stacks;bool grandchild;
                /* round 28: the queued removal: the child's QUERY_REMOVE veto, a RemovalRelations device and
                 * its veto, the IRP order (seq: 'q' query-remove, 'c' cancel, 'r' remove; upper case for the
                 * relation), the location CANCEL_REMOVE reached the child with. */
                bool child_veto,removal_relation,relation_veto;uint32_t relation;unsigned removal_queries;
                char seq[16];unsigned seqn;uint8_t cancel_location;
                /* round 28: re-enumeration: BusRelations again keeps or drops the child, may add a second. */
                bool drop_child,add_second;uint32_t second;unsigned bus_relations;
                uint32_t extras[8];unsigned extra; } dv;   /* round 30: more children than the old cap */
static void r28_seq(char c) { if(dv.seqn+1<sizeof(dv.seq)) { dv.seq[dv.seqn++]=c;dv.seq[dv.seqn]=0; } }
static int r25_call(void *c,uint32_t routine,unsigned argc,const uint32_t *args,uint32_t *token)
{
    (void)c;if(bq.refuse) return 0;
    assert(!bq.queued && argc>=1 && argc<=2);bq.routine=routine;memcpy(bq.args,args,argc*4);bq.argc=argc;bq.queued=true;bq.done=false;
    *token=++bq.token;return 1;
}
static int r25_result(void *c,uint32_t token,uint32_t *status)
{ (void)c;if(!bq.done || token!=bq.token) return 0;bq.done=bq.queued=false;*status=bq.status;return 1; }
static bool r25_live(void *c) { (void)c;return ndis_host_live(&h); }
static void r25_stop(void *c,const char *why,uint32_t routine) { (void)c;ndis_host_stop(&h,why,0,routine,0); }
/* Round 30: the bus's child table and relation lists (calloc; counted). */
static unsigned r30_bus_blocks;
static void *r30_bus_alloc(void *c,unsigned n) { (void)c;r30_bus_blocks++;return calloc(1,n); }
static void r30_bus_free(void *c,void *p,unsigned n) { (void)c;(void)n;assert(p);r30_bus_blocks--;free(p); }
static const struct ndis_bus_ops r25_ops={0,r25_call,r25_result,r25_live,r25_stop,r30_bus_alloc,r30_bus_free,0};
static void r25_complete(uint32_t irp,uint32_t status,uint32_t information)
{ uint32_t io[2]={status,information},call[4];assert(wr(0,irp+0x18,io,8) && r22_loop(OP_IRP_COMPLETE,2,irp,0,call)==0); }
static uint32_t r25_multi(const char *a,const char *b)
{
    size_t la=strlen(a),lb=b?strlen(b):0;uint32_t units=(uint32_t)(la+1+(b?lb+1:0)+1),at=ndis_nt_pool(&r,0,units*2,0x52);assert(at);
    uint32_t k=0;uint16_t u;
    for(size_t i=0;i<=la;i++) { u=(uint8_t)a[i];assert(wr(0,at+2*k++,&u,2)); }
    for(size_t i=0;b && i<=lb;i++) { u=(uint8_t)b[i];assert(wr(0,at+2*k++,&u,2)); }
    u=0;assert(wr(0,at+2*k,&u,2));return at;
}
/* Run the queued routine as the emulated driver would. */
static void r25_run(void)
{
    if(!bq.queued || bq.done || dv.hang) return;
    uint32_t status=0;
    if(bq.routine==R26_UNLOAD) {                                    /* round 26: the bus driver's DriverUnload */
        if(bq.argc) { assert(bq.argc==1 && bq.args[0]==dv.driver);dv.unloads++;bq.argc=0; }   /* counted once */
        if(dv.hang_unload) return;
        bq.status=0;bq.done=true;return;
    }
    if(bq.routine==ndis_nt_invalid_request(&services)) {           /* round 26: the I/O manager's IopInvalidDeviceRequest */
        dv.invalid_calls++;r25_complete(bq.args[1],0xc0000010u,0);bq.status=0xc0000010u;bq.done=true;return;
    }
    if(rb->phase==NDIS_BUS_ENTRY) {
        assert(bq.routine==R25_ROUTINE && bq.args[0]==dv.driver && bq.args[1]==dv.path);
        if(dv.entry_fail) status=0xc0000001u;
        else {
            uint32_t dispatch=dv.null_dispatch?0:R25_ROUTINE,extension;
            if(!dv.unset_dispatch) assert(wr(0,dv.driver+0x38+0x1b*4,&dispatch,4));
            assert(rd(0,dv.driver+0x18,&extension,4));
            uint32_t add=dv.no_add?0:R25_ROUTINE;assert(wr(0,extension+4,&add,4));
            if(dv.unload) { uint32_t u=R26_UNLOAD;assert(wr(0,dv.driver+0x34,&u,4)); }
        }
    } else if(rb->phase==NDIS_BUS_ADD) {
        assert(bq.args[0]==dv.driver && bq.args[1]==r21_pdo);
        dv.fdo=r23_device(dv.driver,0x40,0,0x2a,0);
        uint32_t a2[2]={dv.fdo,r21_pdo},flags;assert(nt_op(R23_ATTACH,a2,2)==r21_pdo);
        assert(rd(0,dv.fdo+0x1c,&flags,4));flags&=~0x80u;assert(wr(0,dv.fdo+0x1c,&flags,4));
    } else {
        const uint32_t device=bq.args[0],irp=bq.args[1];uint32_t cur;uint8_t st[0x24];
        assert(rd(0,irp+0x60,&cur,4) && rd(0,cur,st,0x24) && st[0]==0x1b && pe_u32(st+0x14)==device);
        const uint8_t minor=st[1];const uint32_t p0=pe_u32(st+4);
        uint32_t preset;assert(rd(0,irp+0x18,&preset,4));
        if(device==dv.fdo) {
            if(minor==0x00) {
                dv.starts++;assert(p0==dv.raw && pe_u32(st+8)==dv.translated && preset==0xc00000bbu);
                if(dv.start_fail) { status=0xc0000182u;r25_complete(irp,status,0); }
                else {                                                   /* IoSkipCurrentIrpStackLocation + IoCallDriver(PDO) */
                    uint8_t loc;assert(rd(0,irp+0x23,&loc,1));loc++;cur+=0x24;assert(wr(0,irp+0x23,&loc,1) && wr(0,irp+0x60,&cur,4));
                    uint32_t call[4];status=(uint32_t)r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call);
                }
            } else if(minor==0x07 && p0==3) {                            /* round 33: the removal's RemovalRelations (none) */
                status=preset;r25_complete(irp,preset,0);
            } else if(minor==0x07 && rb->phase==NDIS_BUS_REENUMERATE) { /* round 28: BusRelations again */
                assert(p0==0 && dv.child);uint32_t body[12]={0};dv.bus_relations++;
                if(!dv.drop_child) { assert(nt_op(45,&dv.child,1)>1);body[1+body[0]++]=dv.child; }
                if(dv.add_second && !dv.second) {
                    dv.second=r23_device(dv.driver,0x10,0,0x17,0);uint32_t flags;
                    assert(rd(0,dv.second+0x1c,&flags,4));flags&=~0x80u;assert(wr(0,dv.second+0x1c,&flags,4));
                }
                if(dv.add_second) { assert(nt_op(45,&dv.second,1)>=1);body[1+body[0]++]=dv.second; }
                for(unsigned k=0;k<dv.extra;k++) {                       /* round 30 */
                    if(!dv.extras[k]) {
                        dv.extras[k]=r23_device(dv.driver,0x10,0,0x17,0);uint32_t flags;
                        assert(rd(0,dv.extras[k]+0x1c,&flags,4));flags&=~0x80u;assert(wr(0,dv.extras[k]+0x1c,&flags,4));
                    }
                    assert(nt_op(45,&dv.extras[k],1)>=1);body[1+body[0]++]=dv.extras[k];
                }
                uint32_t rel=ndis_nt_pool(&r,0,4+4*body[0],0x53);assert(wr(0,rel,body,4+4*body[0]));r25_complete(irp,0,rel);status=0;
            } else if(minor==0x07) {
                assert(p0==0);                                           /* BusRelations */
                dv.child=r23_device(dv.driver,0x10,r23_wide("\\Device\\NVNET_DEV0000"),0x17,0);
                uint32_t flags;assert(rd(0,dv.child+0x1c,&flags,4));flags&=~0x80u;assert(wr(0,dv.child+0x1c,&flags,4));
                assert(nt_op(45,&dv.child,1)==1);                        /* ObReferenceObject for the PnP manager */
                uint32_t rel=ndis_nt_pool(&r,0,8,0x53),body[2]={1,dv.bad_relations?0x7777u:dv.child};assert(wr(0,rel,body,8));
                if(dv.pend) { st[3]|=1;assert(wr(0,cur+3,&st[3],1));dv.pended=irp;status=0x103;
                              assert(wr(0,irp+0x1c,&rel,4)); }           /* IoMarkIrpPending; completed later */
                else if(dv.not_complete) status=0;
                else { r25_complete(irp,0,rel);status=0; }
            } else if(minor==0x09 || minor==0x14) {                       /* round 27: the post-start pass */
                dv.fdo_posts++;
                if(minor==0x14 && dv.bus_state) { status=0;r25_complete(irp,0,dv.bus_state); }
                else {                                                   /* passed down to the PCI PDO */
                    uint8_t loc;assert(rd(0,irp+0x23,&loc,1));loc++;cur+=0x24;assert(wr(0,irp+0x23,&loc,1) && wr(0,irp+0x60,&cur,4));
                    uint32_t call[4];status=(uint32_t)r22_loop(OP_IRP_CALL,0,r21_pdo,irp,call);
                }
            } else if(minor==0x01) { dv.query_removes++;status=dv.veto?0xc0000001u:0;r25_complete(irp,status,0); }
            else if(minor==0x03) { dv.cancels++;r25_complete(irp,0,0); }
            else if(minor==0x02) {
                dv.removes++;assert(nt_op(R23_DETACH,&r21_pdo,1)==0);r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&dv.fdo,1)==0);
            } else assert(0);
        } else if(dv.relation && device==dv.relation) {                    /* round 28: a removal relation */
            if(minor==0x01) { r28_seq('Q');status=dv.relation_veto?0xc0000001u:0;r25_complete(irp,status,0); }
            else if(minor==0x03) { r28_seq('C');r25_complete(irp,0,0); }
            else if(minor==0x02) { r28_seq('R');r25_complete(irp,0,0); }
            else assert(0);
        } else if(dv.extra && (device==dv.extras[0] || device==dv.extras[1] || device==dv.extras[2] || device==dv.extras[3] ||
                               device==dv.extras[4] || device==dv.extras[5] || device==dv.extras[6] || device==dv.extras[7])) {
            /* round 30: the children past the old cap of four, each a devnode with its own instance id */
            unsigned k=0;while(dv.extras[k]!=device) k++;
            char instance[4]={'2',(char)('0'+k),0,0};
            if(minor==0x13) {
                uint32_t id=p0==0 || p0==1?r25_multi(R25_GUID "\\NVNET_EXTRA",0):p0==3?r25_multi(instance,0):0;
                if(id) { status=0;r25_complete(irp,0,id); } else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x17 || minor==0x01 || minor==0x03) { r25_complete(irp,0,0); }   /* SURPRISE/QUERY/CANCEL_REMOVE */
            else if(minor==0x02) { r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&dv.extras[k],1)==0);dv.extras[k]=0; }
            else { status=preset;r25_complete(irp,preset,0); }
        } else if(dv.second && device==dv.second) {                      /* round 28: a child the re-enumeration found */
            if(minor==0x13) {
                uint32_t id=p0==0?r25_multi(R25_GUID "\\NVNET_SECOND",0):p0==1?r25_multi(R25_GUID "\\NVNET_SECOND",0):p0==3?r25_multi("01",0):0;
                if(id) { status=0;r25_complete(irp,0,id); } else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x17) { r28_seq('S');r25_complete(irp,0,0); }
            else if(minor==0x02) { r28_seq('X');r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&dv.second,1)==0); }
            else { status=preset;r25_complete(irp,preset,0); }
        } else {
            assert(device==dv.child);
            if(minor==0x13) {
                dv.ids++;uint32_t id=0;
                if(p0==0) id=r25_multi(dv.bad_id?R25_GUID "\\NVNET,DEV00DF":R25_GUID "\\NVNET_DEV00DF",0);
                else if(p0==1) id=r25_multi(R25_GUID "\\NVNET_DEV00DF",R25_GUID "\\NVNET dev");
                else if(p0==3) id=r25_multi("00",0);
                if(id) { status=0;r25_complete(irp,0,id); } else { status=preset;r25_complete(irp,preset,0); }  /* not handled: the status stays */
            } else if(minor==0x09) {
                dv.caps++;uint8_t c[0x40];assert(rd(0,p0,c,0x40) && pe_u16(c)==0x40 && pe_u16(c+2)==1 && pe_u32(c+8)==0xffffffffu &&
                                                pe_u32(c+0xc)==0xffffffffu);
                pe_put32(c+4,0x10u|0x40u);assert(wr(0,p0,c,0x40));r25_complete(irp,0,0);   /* Removable, SilentInstall */
            } else if(minor==0x01) { dv.query_removes++;r28_seq('q');status=dv.child_veto?0xc0000001u:0;r25_complete(irp,status,0); }
            else if(minor==0x03) { dv.cancels++;r28_seq('c');assert(rd(0,irp+0x23,&dv.cancel_location,1));r25_complete(irp,0,0); }
            else if(minor==0x02) { dv.removes++;r28_seq('r');r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&dv.child,1)==0); }
            else if(minor==0x17) { r28_seq('s');r25_complete(irp,0,0); }       /* round 28: IRP_MN_SURPRISE_REMOVAL */
            else if(minor==0x0c) {                                       /* round 26: DeviceText; LocaleId 0x409 */
                dv.texts++;assert(pe_u32(st+8)==0x409 && p0<=1);
                if(!p0 && dv.describe) { status=0;r25_complete(irp,0,r25_multi("NVIDIA nForce Networking Controller",0)); }
                else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x15) { dv.bus_infos++;status=preset;r25_complete(irp,preset,0); }
            else if(minor==0x0a || minor==0x0b) {
                dv.resource_queries++;
                const uint8_t *t=minor==0x0a?dv.boot:dv.requirements;uint32_t n=minor==0x0a?dv.boot_bytes:dv.requirements_bytes;
                if(t) { uint32_t at=ndis_nt_pool(&r,0,n,0x59);assert(at && wr(0,at,t,n));status=0;r25_complete(irp,0,at); }
                else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x0d) {                                     /* FILTER: Information preset to the list */
                dv.filters++;uint32_t info;assert(rd(0,irp+0x1c,&info,4) && info==p0);
                if(dv.replacement) {                                     /* a function driver's new list; the old one freed */
                    if(info) assert(nt_op(OP_POOL_FREE_R26,&info,1)==0);
                    uint32_t at=ndis_nt_pool(&r,0,dv.replacement_bytes,0x5a);assert(at && wr(0,at,dv.replacement,dv.replacement_bytes));
                    status=0;r25_complete(irp,0,at);
                } else { status=preset;r25_complete(irp,preset,info); } /* the bus driver leaves IoStatus as is */
            } else if(minor==0x00) {
                dv.child_starts++;dv.child_start[0]=p0;dv.child_start[1]=pe_u32(st+8);
                assert(rd(0,irp+0x23,&dv.start_location,1) && rd(0,irp+0x22,&dv.start_stacks,1));
                dv.start_device=pe_u32(st+0x14);
                status=dv.child_start_fail?0xc0000182u:0;r25_complete(irp,status,0);
            } else if(minor==0x14) {                                     /* round 27: QUERY_PNP_DEVICE_STATE */
                dv.child_states++;
                if(dv.child_state) { status=0;r25_complete(irp,0,dv.child_state); } else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x07 && p0==3) {                            /* round 28: RemovalRelations */
                dv.removal_queries++;
                if(dv.removal_relation) {
                    dv.relation=r23_device(dv.driver,0x10,0,0x17,0);assert(nt_op(45,&dv.relation,1)==1);
                    uint32_t rel=ndis_nt_pool(&r,0,8,0x53),body[2]={1,dv.relation};assert(wr(0,rel,body,8));status=0;r25_complete(irp,0,rel);
                } else { status=preset;r25_complete(irp,preset,0); }
            } else if(minor==0x07) {                                     /* round 27: the started child's BusRelations */
                dv.child_relations++;
                if(dv.grandchild) {
                    uint32_t g=r23_device(dv.driver,0x10,0,0x17,0),flags;assert(rd(0,g+0x1c,&flags,4));flags&=~0x80u;assert(wr(0,g+0x1c,&flags,4));
                    assert(nt_op(45,&g,1)==1);
                    uint32_t rel=ndis_nt_pool(&r,0,8,0x53),body[2]={1,g};assert(wr(0,rel,body,8));status=0;r25_complete(irp,0,rel);
                } else { status=preset;r25_complete(irp,preset,0); }
            } else assert(0);
        }
    }
    bq.status=status;bq.done=true;
}
static int r25_drive(uint64_t now)
{
    for(unsigned i=0;i<256;i++) { int v=ndis_bus_poll(&bus,now);if(v!=-EAGAIN) return v;if(!bq.queued || dv.hang) return v;r25_run(); }
    return -EAGAIN;
}
static void r25_setup(void)
{
    /* A bus-driver host: the PCI PDO made before AddDevice, nothing attached, no NDIS FDO yet. */
    r21_setup();r.device_pdo=r.device_fdo=0;r21_pdo=ndis_nt_pci_pdo(&services);
    uint8_t o[0xb8];assert(r21_pdo && ndis_nt_pci_pdo(&services)==r21_pdo && rd(0,r21_pdo,o,0xb8) && pe_u16(o)==3 && o[0x30]==1 &&
                           pe_u32(o+0x1c)==0x1000 && pe_u32(o+0x2c)==4 && !pe_u32(o+0x10));
    memset(&bq,0,sizeof(bq));memset(&dv,0,sizeof(dv));
    dv.driver=ndis_nt_driver_create(&services,0x100000,0x10000,R25_ROUTINE,"nvnetbus");assert(dv.driver);
    dv.path=ndis_nt_pool(&r,0,8,0x54);dv.raw=ndis_nt_pool(&r,0,40,0x55);dv.translated=ndis_nt_pool(&r,0,40,0x56);
    assert(ndis_bus_start(&bus,&services,&r25_ops,dv.driver,dv.path,r21_pdo,dv.raw,dv.translated));
}
static void round25_bus(unsigned *faults)
{
    /* The DRIVER_OBJECT and DRIVER_EXTENSION as IopInitializeDriverModule leaves them before DriverEntry. */
    r25_setup();uint8_t d[0xa8+0x14];assert(rd(0,dv.driver,d,sizeof(d)));
    assert(pe_u16(d)==4 && pe_u16(d+2)==0xa8 && pe_u32(d+0xc)==0x100000 && pe_u32(d+0x10)==0x10000 && pe_u32(d+0x18)==dv.driver+0xa8 &&
           pe_u32(d+0x2c)==R25_ROUTINE && pe_u32(d+0xa8)==dv.driver && !pe_u32(d+0xac) && pe_u16(d+0xb4)==16 && pe_u16(d+0xb6)==18 &&
           r23_wide_at(pe_u32(d+0xb8),"nvnetbus"));
    for(unsigned m=0;m<28;m++) assert(pe_u32(d+0x38+m*4)==0x500000u+198u*32u);   /* round 26: IopInvalidDeviceRequest */
    /* Bring-up: DriverEntry, AddDevice, START (down to the PCI PDO), BusRelations, then the child's
     * DeviceID, capabilities, InstanceID, HardwareIDs and CompatibleIDs (not handled). */
    assert(r25_drive(0)==0 && bus.phase==NDIS_BUS_ENUMERATED && ndis_host_live(&h));
    assert(dv.starts==1 && bus.children==1 && bus.child[0].pdo==dv.child && dv.ids==4 && dv.caps==1);
    assert(dv.texts==2 && dv.bus_infos==1 && dv.resource_queries==2 && !bus.child[0].description[0] && !bus.child[0].bus_info_ok &&
           !bus.child[0].boot_bytes && !bus.child[0].requirements_bytes);   /* round 26: nothing answered */
    uint32_t flags,count;assert(rd(0,dv.child+0x1c,&flags,4) && (flags&0x1000u) && rd(0,dv.child+4,&count,4) && count==1);
    assert(rd(0,r21_pdo+0x10,&count,4) && count==dv.fdo && rd(0,dv.fdo+4,&count,4) && count==0 && !services.pnp_call.live);
    const struct ndis_bus_child *c=&bus.child[0];
    assert(c->device_ok && !strcmp(c->device_id,R25_GUID "\\NVNET_DEV00DF") && c->instance_ok && !strcmp(c->instance_id,"00"));
    assert(c->hardware_ok && !strcmp(c->hardware_ids,R25_GUID "\\NVNET_DEV00DF") &&
           !strcmp(c->hardware_ids+strlen(c->hardware_ids)+1,R25_GUID "\\NVNET_dev"));    /* ' ' read as '_' */
    assert(!c->compatible_ok && c->capabilities_ok && c->capabilities==0x50u);
    /* nvenetfd.inf's Models entry for the child: a hardware ID match at position 0. */
    const char *model[1]={"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF"};
    assert(ndis_bus_id_score(c->hardware_ids,c->compatible_ids,model,1)==0);
    const char *other[1]={R25_GUID "\\NVNET_DEV008C"};assert(ndis_bus_id_score(c->hardware_ids,c->compatible_ids,other,1)==NDIS_BUS_NO_MATCH);
    /* The miniport binds to the child: NdisMGetDeviceProperty returns it as PDO and next device, NDIS's
     * FDO attached above it (StackSize 2); unbinding detaches the FDO again. */
    assert(!ndis_nt_pnp_child_bind(&services,dv.fdo) && ndis_nt_pnp_child_bind(&services,dv.child) && !ndis_nt_pnp_child_bind(&services,dv.child));
    uint32_t out=ndis_nt_pool(&r,0,20,0x57),gp[6]={mp.adapter,out,out+4,out+8,0,0},v[3];uint8_t f[0xb8];
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,gp,6) && rd(0,out,v,12) && v[0]==dv.child && v[2]==dv.child && v[1]==r.device_fdo && v[1]);
    assert(rd(0,v[1],f,0xb8) && f[0x30]==2 && pe_u32(f+0x2c)==0x17 && rd(0,dv.child+0x10,&count,4) && count==v[1]);
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,gp,6) && rd(0,out+4,&count,4) && count==v[1]);
    assert(ndis_nt_pnp_child_bind(&services,0) && rd(0,dv.child+0x10,&count,4) && !count && !r.device_child && ndis_host_live(&h));
    /* Removal: QUERY_REMOVE child then bus device, REMOVE child (its devnode reference dropped: the
     * deletion the driver asked for completes) then the bus device (detached, deleted). */
    assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && bus.phase==NDIS_BUS_REMOVED && dv.query_removes==2 && dv.removes==2 && !dv.cancels);
    assert(!ndis_nt_allocation_at(&r,dv.child) && !ndis_nt_allocation_at(&r,dv.fdo) && rd(0,r21_pdo+0x10,&count,4) && !count && ndis_host_live(&h));
    /* A vetoed removal: QUERY_REMOVE fails at the bus device; CANCEL_REMOVE to the child and the bus
     * device; nothing removed; a later removal proceeds. */
    r25_setup();assert(r25_drive(0)==0);dv.veto=true;
    assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && bus.phase==NDIS_BUS_VETOED && bus.failure==0xc0000001u && dv.cancels==2 && !dv.removes);
    assert(ndis_nt_allocation_at(&r,dv.child) && ndis_nt_allocation_at(&r,dv.fdo));
    dv.veto=false;assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && bus.phase==NDIS_BUS_REMOVED && dv.removes==2);
    /* BusRelations pended: the PnP manager waits for the completion (IoStatusBlock's status). */
    r25_setup();dv.pend=true;assert(r25_drive(0)==-EAGAIN && bus.phase==NDIS_BUS_RELATIONS && bus.irp_wait);
    assert(r25_drive(NDIS_BUS_CALL_US-1)==-EAGAIN);
    uint32_t rel;assert(rd(0,dv.pended+0x1c,&rel,4));r25_complete(dv.pended,0,rel);dv.pend=false;
    assert(r25_drive(NDIS_BUS_CALL_US-1)==0 && bus.children==1 && bus.child[0].device_ok);
    /* A NULL dispatch entry is IopInvalidDeviceRequest: START fails with STATUS_INVALID_DEVICE_REQUEST. */
    r25_setup();dv.null_dispatch=true;assert(r25_drive(0)==-ENODEV && !strcmp(bus.reason,"start-failed") && bus.failure==0xc0000010u);
    /* Driver refusals: no device, the host stays live for an orderly stop; a failed START is removed. */
    r25_setup();dv.entry_fail=true;assert(r25_drive(0)==-ENODEV && !strcmp(bus.reason,"driver-entry-failed") && ndis_host_live(&h));
    r25_setup();dv.no_add=true;assert(r25_drive(0)==-ENODEV && !strcmp(bus.reason,"no-add-device"));
    r25_setup();dv.start_fail=true;assert(r25_drive(0)==-ENODEV && bus.failure==0xc0000182u && dv.starts==1);
    assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && bus.phase==NDIS_BUS_REMOVED && dv.query_removes==1 && dv.removes==1);
    /* An invalid device ID (a comma) is not recorded; not a fault. */
    r25_setup();dv.bad_id=true;assert(r25_drive(0)==0 && !bus.child[0].device_ok && !bus.child[0].device_id[0] && bus.child[0].hardware_ok);
    /* Contained faults: a routine that never returns, a pended IRP never completed, a dispatch that
     * returns without completing or pending, a relation naming an unknown object, a refused queue. */
    r25_setup();dv.hang=true;assert(r25_drive(0)==-EAGAIN);assert(r25_drive(NDIS_BUS_CALL_US)==-EIO && !ndis_host_live(&h) &&
        !strcmp(bus.reason,"bus-driver-entry-hang"));(*faults)++;
    r25_setup();dv.pend=true;assert(r25_drive(0)==-EAGAIN);assert(r25_drive(NDIS_BUS_CALL_US)==-EIO && !ndis_host_live(&h) &&
        !strcmp(bus.reason,"bus-irp-completion-hang"));(*faults)++;
    r25_setup();dv.not_complete=true;assert(r25_drive(0)==-EIO && !ndis_host_live(&h));(*faults)++;
    r25_setup();dv.bad_relations=true;assert(r25_drive(0)==-EIO && !ndis_host_live(&h));(*faults)++;
    r25_setup();bq.refuse=true;assert(r25_drive(0)==-EIO && !ndis_host_live(&h) && !strcmp(bus.reason,"bus-call-queue"));(*faults)++;
    {   /* NdisMGetDeviceProperty in a bus host with no child bound. */
        r25_setup();uint32_t o2=ndis_nt_pool(&r,0,8,0x58),g2[6]={mp.adapter,o2,0,0,0,0};
        (void)svc(NDIS_OP_NdisMGetDeviceProperty,g2,6);assert(!ndis_host_live(&h));(*faults)++;
    }
    /* The identifier score's four match types (Microsoft "Identifier Score"). */
    const char hw[]="A\\X\0A\\Y\0",cid[]="C\\P\0C\\Q\0";
    const char *m1[2]={"a\\y","Z"},*m2[3]={"Z","Z2","A\\Y"},*m3[1]={"C\\Q"},*m4[3]={"Z","N","C\\Q"},*m5[2]={"Z","N"};
    assert(ndis_bus_id_score(hw,cid,m1,2)==1 && ndis_bus_id_score(hw,cid,m2,3)==0x1001 && ndis_bus_id_score(hw,cid,m3,1)==0x2001 &&
           ndis_bus_id_score(hw,cid,m4,3)==0x3101 && ndis_bus_id_score(hw,cid,m5,2)==NDIS_BUS_NO_MATCH);
    printf("PASS NT round 25 bus-driver host: DRIVER_OBJECT/EXTENSION, DriverEntry, AddDevice, START to the PCI PDO, BusRelations "
           "(DO_BUS_ENUMERATED_DEVICE), child DeviceID/capabilities/InstanceID/HardwareIDs/CompatibleIDs as IopValidateID, a pended "
           "IRP, IopInvalidDeviceRequest, the miniport bound to the child (NdisMGetDeviceProperty), orderly and vetoed removal, three driver refusals, identifier scores, 6 contained faults\n");
}
/* fx-ndis round 26. Decision 1: MajorFunction entries left by DriverEntry are the host's
 * IopInvalidDeviceRequest veneer; the PnP manager calls it like any dispatch routine. Decision 2:
 * the child's DeviceText, bus information, boot configuration and requirements; FILTER; the
 * assignment from the PCI function (port 0x3000-0x301f, line 11); START with the lists; NDIS
 * answering from them; conflicts and failed STARTs as device problems; the lists freed at removal. */
static void r26_le16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void r26_le32(uint8_t *p,uint32_t v) { r26_le16(p,(uint16_t)v);r26_le16(p+2,(uint16_t)(v>>16)); }
static uint32_t r26_requirement(uint8_t *list,unsigned index,uint8_t option,uint8_t type,uint32_t length,uint32_t alignment,
                                uint32_t min,uint32_t max)
{
    uint8_t *d=list+0x28+index*32;memset(d,0,32);d[0]=option;d[1]=type;d[2]=type==2?3:1;r26_le16(d+4,type==1?1:0);
    if(type==2) { r26_le32(d+8,min);r26_le32(d+12,max); }
    else { r26_le32(d+8,length);r26_le32(d+12,alignment);r26_le32(d+16,min);r26_le32(d+24,max); }
    uint32_t count=index+1,bytes=0x28+count*32;
    r26_le32(list,bytes);r26_le32(list+4,5);r26_le32(list+0x1c,1);r26_le16(list+0x20,1);r26_le16(list+0x22,1);r26_le32(list+0x24,count);
    return bytes;
}
static void round26_bus(unsigned *faults)
{
    (void)faults;
    /* Decision 1: DriverEntry leaves MajorFunction[IRP_MJ_PNP] as the I/O manager set it: START reaches the
     * IopInvalidDeviceRequest veneer, which fails it with STATUS_INVALID_DEVICE_REQUEST; not a fault. */
    r25_setup();dv.unset_dispatch=true;
    assert(r25_drive(0)==-ENODEV && !strcmp(bus.reason,"start-failed") && bus.failure==0xc0000010u && dv.invalid_calls==1 && ndis_host_live(&h));
    /* The miniport's own DRIVER_OBJECT image gets the same entries (installed.c). */
    uint8_t object[NDIS_NT_DRIVER_OBJECT]={0};ndis_nt_driver_dispatch_init(&services,object);
    for(unsigned m=0;m<28;m++) assert(pe_u32(object+0x38+m*4)==ndis_nt_invalid_request(&services));
    struct ndis_nt_services none={0};assert(!ndis_nt_invalid_request(&none));
    /* A routine outside the image and the veneer is still refused (round 23's check kept). */
    /* Decision 2: the enumeration's new queries; a description, nothing else. */
    r25_setup();dv.describe=true;assert(r25_drive(0)==0 && dv.texts==2 && dv.bus_infos==1 && dv.resource_queries==2);
    const struct ndis_bus_child *c=&bus.child[0];
    const char *want="NVIDIA nForce Networking Controller";
    for(unsigned i=0;;i++) { assert(c->description[i]==(uint8_t)want[i]);if(!want[i]) break; }
    assert(!c->location[0] && !c->boot_bytes && !c->requirements_bytes);
    struct ndis_pnp_function f;uint8_t partial[64];unsigned pn=irp_resources(0,partial,sizeof(partial));
    assert(ndis_pnp_function_from_partial(&f,partial,pn,0) && f.count==1 && f.irq==11);
    /* No boot configuration, no requirements: FILTER (Information the NULL list), START with NULL lists. */
    unsigned allocations=r.allocation_count;
    assert(ndis_bus_child_start(&bus,0,&f) && !ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && bus.phase==NDIS_BUS_ENUMERATED);
    assert(c->started && !c->problem && !c->raw && dv.filters==1 && dv.child_starts==1 && !dv.child_start[0] && !dv.child_start[1]);
    assert(r.allocation_count==allocations && !ndis_bus_child_start(&bus,0,&f));
    assert(ndis_services_child_resources(&ns,0,0,0));
    uint32_t out=ndis_nt_pool(&r,0,256,0x5b),qa[4]={out,mp.adapter,out+16,out+8},size=200;assert(wr(0,out+8,&size,4));
    assert(!svc(NDIS_OP_NdisMQueryAdapterResources,qa,4) && rd(0,out,&size,4) && size==NDIS_FAILURE);
    uint32_t pa[3]={mp.adapter,0,out+4};assert(svc(NDIS_OP_NdisMPciAssignResources,pa,3)==NDIS_FAILURE && rd(0,out+4,&size,4) && !size);
    /* A boot configuration inside the function (port 0x3000-0x301f, line 11): kept as it is. */
    static uint8_t boot[52];memset(boot,0,sizeof(boot));
    r26_le32(boot,1);r26_le32(boot+4,5);r26_le16(boot+12,1);r26_le16(boot+14,1);r26_le32(boot+16,2);
    boot[20]=1;boot[21]=1;r26_le16(boot+22,1);r26_le32(boot+24,0x3000);r26_le32(boot+32,0x20);
    boot[36]=2;boot[37]=3;r26_le32(boot+40,11);r26_le32(boot+44,11);r26_le32(boot+48,0xffffffffu);
    r25_setup();dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r25_drive(0)==0 && c->boot_bytes==sizeof(boot) && !memcmp(c->boot,boot,sizeof(boot)));
    assert(ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && c->started && c->resource_bytes==sizeof(boot) && c->raw && c->translated);
    assert(dv.child_start[0]==c->raw && dv.child_start[1]==c->translated);
    uint8_t list[64];assert(rd(0,c->raw,list,sizeof(boot)) && !memcmp(list,boot,sizeof(boot)));
    assert(rd(0,c->translated,list,sizeof(boot)) && pe_u32(list+24)==0x3000 && pe_u32(list+40)==16 && pe_u32(list+44)==0x3b);
    /* NDIS answers from START's lists: NdisMQueryAdapterResources the partial list, NdisMPciAssignResources
     * &List[0].PartialResourceList, NdisMGetDeviceProperty the pair. */
    assert(ndis_services_child_resources(&ns,c->raw,c->translated,c->resource_bytes));
    size=200;assert(wr(0,out+8,&size,4) && !svc(NDIS_OP_NdisMQueryAdapterResources,qa,4) && rd(0,out,&size,4) && size==NDIS_SUCCESS);
    assert(rd(0,out+8,&size,4) && size==40 && rd(0,out+16,list,40) && !memcmp(list,boot+12,40));
    size=8;assert(wr(0,out+8,&size,4) && !svc(NDIS_OP_NdisMQueryAdapterResources,qa,4) && rd(0,out,&size,4) && size==NDIS_INVALID_LENGTH);
    assert(svc(NDIS_OP_NdisMPciAssignResources,pa,3)==NDIS_SUCCESS && rd(0,out+4,&size,4) && size==c->raw+12);
    assert(ndis_nt_pnp_child_bind(&services,dv.child));
    uint32_t gp[6]={mp.adapter,out+32,0,0,out+40,out+44},v[2];
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,gp,6) && rd(0,out+40,v,8) && v[0]==c->raw && v[1]==c->translated);
    assert(ndis_nt_pnp_child_bind(&services,0));
    assert(!ndis_services_child_resources(&ns,c->raw,c->translated,c->resource_bytes-1));    /* not a whole list */
    /* Removal frees the child's lists with it. */
    uint32_t raw=c->raw,translated=c->translated;
    assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && bus.phase==NDIS_BUS_REMOVED && !c->raw &&
           !ndis_nt_allocation_at(&r,raw) && !ndis_nt_allocation_at(&r,translated) && ndis_host_live(&h));
    /* Requirements only: the required port (16 bytes at 0x3000), a preferred line 5 the function lacks,
     * then its alternative 10-11 (line 11). */
    static uint8_t req[0x28+3*32];memset(req,0,sizeof(req));
    r26_requirement(req,0,0,1,0x10,0x10,0x3000,0x301f);r26_requirement(req,1,NDIS_PNP_PREFERRED,2,0,0,5,5);
    uint32_t req_bytes=r26_requirement(req,2,NDIS_PNP_ALTERNATIVE,2,0,0,10,11);
    r25_setup();dv.requirements=req;dv.requirements_bytes=req_bytes;assert(r25_drive(0)==0 && c->requirements_bytes==req_bytes);
    assert(ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && c->started && c->resource_bytes==52);
    assert(rd(0,c->raw,list,52) && pe_u32(list+16)==2 && list[20]==1 && pe_u32(list+24)==0x3000 && pe_u32(list+32)==0x10 &&
           list[36]==2 && pe_u32(list+40)==11 && pe_u32(list+44)==11 && pe_u32(list+48)==0xffffffffu);
    /* FILTER returning a new list (the driver frees the one it was given): the new list is assigned. */
    static uint8_t other[0x28+32];memset(other,0,sizeof(other));
    uint32_t other_bytes=r26_requirement(other,0,0,1,0x8,0x8,0x3010,0x301f);
    r25_setup();dv.requirements=req;dv.requirements_bytes=req_bytes;dv.replacement=other;dv.replacement_bytes=other_bytes;
    assert(r25_drive(0)==0);allocations=r.allocation_count;
    assert(ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && c->started && c->resource_bytes==36 &&
           rd(0,c->raw,list,36) && pe_u32(list+24)==0x3010 && pe_u32(list+32)==8 && c->requirements_bytes==other_bytes);
    assert(r.allocation_count==allocations+2);                       /* only the two START lists stay */
    /* A requirement outside the function: CM_PROB_NORMAL_CONFLICT, no START, the host live. */
    static uint8_t far[0x28+32];memset(far,0,sizeof(far));uint32_t far_bytes=r26_requirement(far,0,0,1,0x10,1,0x4000,0x40ff);
    r25_setup();dv.requirements=far;dv.requirements_bytes=far_bytes;
    assert(r25_drive(0)==0 && ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && !c->started && c->problem==12 &&
           !strcmp(c->problem_reason,"resource-conflict") && !dv.child_starts && !c->raw && ndis_host_live(&h));
    /* A boot configuration outside the function with no requirements is dropped (IopAssignDeviceResources):
     * the child starts with no resources. */
    static uint8_t outside[52];memcpy(outside,boot,sizeof(outside));r26_le32(outside+24,0x5000);
    r25_setup();dv.boot=outside;dv.boot_bytes=sizeof(outside);
    assert(r25_drive(0)==0 && ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && c->started && !c->resource_bytes && !dv.child_start[0]);
    /* A failed START: CM_PROB_FAILED_START with the status; the lists stay until removal. */
    r25_setup();dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.child_start_fail=true;
    assert(r25_drive(0)==0 && ndis_bus_child_start(&bus,0,&f) && r25_drive(0)==0 && !c->started && c->problem==10 &&
           c->failure_status==0xc0000182u && c->raw && ndis_host_live(&h));
    raw=c->raw;assert(ndis_bus_remove(&bus) && r25_drive(0)==0 && !ndis_nt_allocation_at(&r,raw));
    /* A malformed boot list is ignored at enumeration (no boot configuration). */
    static uint8_t bad[52];memcpy(bad,boot,sizeof(bad));r26_le32(bad+16,9);
    r25_setup();dv.boot=bad;dv.boot_bytes=sizeof(bad);assert(r25_drive(0)==0 && !c->boot_bytes);
    printf("PASS NT round 26 bus-driver host: IopInvalidDeviceRequest veneer in every MajorFunction entry (bus and miniport "
           "objects), DeviceText/bus information/boot configuration/requirements queries, FILTER (kept and replaced), "
           "assignment from the PCI function, START with raw and translated lists, NDIS answering from them, conflict "
           "and failed START as device problems, lists freed at removal\n");
}
/* fx-ndis round 26 (lead decision 3): the bus package's host sequence (bus.c ndis_bus_host_*). */
static struct ndis_bus_host host;
static void r26_host_setup(const char *service)
{
    r21_setup();r.device_pdo=r.device_fdo=0;memset(&bq,0,sizeof(bq));memset(&dv,0,sizeof(dv));rb=&host.bus;
    uint8_t partial[64];unsigned n=irp_resources(0,partial,sizeof(partial));
    assert(ndis_bus_host_begin(&host,&services,&ns,&r25_ops,0x100000,0x10000,R25_ROUTINE,service,partial,n,0));
    dv.driver=host.driver;dv.path=host.path;dv.raw=host.raw;dv.translated=host.translated;r21_pdo=host.pdo;
}
static int r26_host_drive(uint64_t now,const char *id)
{
    for(unsigned i=0;i<512;i++) { int v=ndis_bus_host_poll(&host,now,id);if(v!=-EAGAIN) return v;if(!bq.queued || dv.hang) return v;r25_run(); }
    return -EAGAIN;
}
/* Round 27: Windows' order after enumeration: the miniport's DriverEntry
 * (the caller's), NDIS's AddDevice (attach), the child's START. */
static int r26_host_up(uint64_t now,const char *id)
{
    int v=r26_host_drive(now,id);
    if(v || host.state!=NDIS_BUS_HOST_ENUMERATED || host.child==NDIS_BUS_NO_CHILD) return v;
    assert(ndis_bus_host_attach(&host) && host.state==NDIS_BUS_HOST_ATTACHED && ndis_bus_host_child_start(&host));
    return r26_host_drive(now,id);
}
static int r26_remove_drive(uint64_t now)
{
    for(unsigned i=0;i<512;i++) { int v=ndis_bus_host_remove_poll(&host,now);if(v!=-EAGAIN) return v;if(!bq.queued || bq.done) return v;r25_run(); }
    return -EAGAIN;
}
static void round26_host(unsigned *faults)
{
    static uint8_t boot[52];memset(boot,0,sizeof(boot));
    r26_le32(boot,1);r26_le32(boot+4,5);r26_le16(boot+12,1);r26_le16(boot+14,1);r26_le32(boot+16,2);
    boot[20]=1;boot[21]=1;r26_le16(boot+22,1);r26_le32(boot+24,0x3000);r26_le32(boot+32,0x20);
    boot[36]=2;boot[37]=3;r26_le32(boot+40,11);r26_le32(boot+44,11);r26_le32(boot+48,0xffffffffu);
    const char *id="{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF";
    /* The bring-up: DriverEntry's RegistryPath names the bus service; START carries the function's lists;
     * the child the package names is started from its boot configuration and the miniport bound to it. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.unload=true;
    struct ndis_nt_string path;assert(rd(0,host.path,&path,8) && r23_wide_at(path.buffer,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nvnetbus"));
    uint8_t list[64];assert(rd(0,host.raw,list,52) && pe_u32(list)==1 && pe_u32(list+4)==5 && pe_u32(list+16)==2 && pe_u32(list+24)==0x3000);
    assert(rd(0,host.translated,list,52) && pe_u32(list+40)==16 && pe_u32(list+44)==0x3b);
    assert(r26_host_up(0,id)==0 && host.state==NDIS_BUS_HOST_READY && dv.starts==1 && dv.child_starts==1);
    assert(r.device_child==dv.child && ns.child_resources && ns.child_bytes==sizeof(boot) && ns.resources_raw==host.bus.child[0].raw);
    /* Removal after the miniport's halt: unbound, the bus removed, DriverUnload(DriverObject) called. */
    assert(ndis_bus_host_remove(&host) && !r.device_child && r26_remove_drive(0)==0 && host.state==NDIS_BUS_HOST_REMOVED);
    assert(dv.removes==2 && dv.unloads==1 && ndis_host_live(&h));
    /* Without DriverUnload the driver stays loaded. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);
    assert(r26_host_up(0,id)==0 && ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && !dv.unloads);
    /* No child carries the package's matching ID: round 27, the bus keeps running and the children have
     * no driver (CM_PROB_FAILED_INSTALL); the bus is still removed in order. */
    r26_host_setup("nvnetbus");
    assert(r26_host_drive(0,"PCI\\VEN_10DE&DEV_00DF")==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.child==NDIS_BUS_NO_CHILD &&
           !strcmp(host.child_reason,"no-matching-child") && host.child_problem==28 && ndis_host_live(&h) && !r.device_child);
    assert(!ndis_bus_host_attach(&host) && !ndis_bus_host_child_start(&host));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && dv.removes==2);
    /* A child requirement outside the function: CM_PROB_NORMAL_CONFLICT, the bus still running. */
    static uint8_t far[0x28+32];memset(far,0,sizeof(far));uint32_t far_bytes=r26_requirement(far,0,0,1,0x10,1,0x4000,0x40ff);
    r26_host_setup("nvnetbus");dv.requirements=far;dv.requirements_bytes=far_bytes;
    assert(r26_host_up(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==12 &&
           !strcmp(host.child_reason,"resource-conflict") && ndis_host_live(&h) && !r.device_child);
    /* The bus driver fails START: CM_PROB_FAILED_START on the bus device. */
    r26_host_setup("nvnetbus");dv.start_fail=true;
    assert(r26_host_drive(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_PROBLEM && host.problem==10 && ndis_host_live(&h));
    /* A vetoed removal: -EBUSY (the caller still stops the host). */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);
    assert(r26_host_up(0,id)==0);dv.veto=true;assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==-EBUSY);
    /* A DriverUnload that does not return: a contained fault after NDIS_BUS_CALL_US. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.unload=true;dv.hang_unload=true;
    assert(r26_host_up(0,id)==0 && ndis_bus_host_remove(&host) && r26_remove_drive(0)==-EAGAIN && dv.unloads==1);
    assert(r26_remove_drive(NDIS_BUS_CALL_US)==-EIO && !ndis_host_live(&h) && host.state==NDIS_BUS_HOST_FAILED);(*faults)++;
    /* Arguments: no service, a malformed function list. */
    r21_setup();r.device_pdo=r.device_fdo=0;uint8_t partial[64];unsigned n=irp_resources(0,partial,sizeof(partial));
    assert(!ndis_bus_host_begin(&host,&services,&ns,&r25_ops,0x100000,0x10000,R25_ROUTINE,"",partial,n,0));
    assert(!ndis_bus_host_begin(&host,&services,&ns,&r25_ops,0x100000,0x10000,R25_ROUTINE,"nvnetbus",partial,n-1,0));
    rb=&bus;
    printf("PASS NT round 26 bus package host: RegistryPath of the bus service, the PCI function's lists in START, the child "
           "named by the package's matching ID started and bound with its lists, removal with and without DriverUnload, "
           "no matching child, conflict, failed START, veto, DriverUnload hang contained\n");
}
/* fx-ndis round 27: Windows' order (DriverEntry, AddDevice, START), NDIS's forward of the child's IRPs,
 * PiStartDeviceFinal's pass after START, a child's problem keeping the bus running, a bus alone. */
static void round27_bus(unsigned *faults)
{
    (void)faults;
    static uint8_t boot[52];memset(boot,0,sizeof(boot));
    r26_le32(boot,1);r26_le32(boot+4,5);r26_le16(boot+12,1);r26_le16(boot+14,1);r26_le32(boot+16,2);
    boot[20]=1;boot[21]=1;r26_le16(boot+22,1);r26_le32(boot+24,0x3000);r26_le32(boot+32,0x20);
    boot[36]=2;boot[37]=3;r26_le32(boot+40,11);r26_le32(boot+44,11);r26_le32(boot+48,0xffffffffu);
    const char *id="{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF";
    /* Enumeration stops before the child: nothing attached, no START, no FILTER. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);
    assert(r26_host_drive(0,id)==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.child==0 && !dv.child_starts && !dv.filters);
    assert(!r.device_child && !r.device_fdo && dv.fdo_posts==2 && host.bus.capabilities_ok && !host.bus.state_ok);
    /* AddDevice: NDIS's FDO (FILE_DEVICE_PHYSICAL_NETCARD, StackSize one more) attached above the child. */
    assert(!ndis_bus_host_child_start(&host) && ndis_bus_host_attach(&host) && !ndis_bus_host_attach(&host));
    uint8_t o[0xb8],c_stack;assert(r.device_child==dv.child && r.device_fdo && rd(0,r.device_fdo,o,0xb8) && rd(0,dv.child+0x30,&c_stack,1));
    uint32_t above;assert(rd(0,dv.child+0x10,&above,4) && above==r.device_fdo && pe_u32(o+0x2c)==0x17 && o[0x30]==c_stack+1);
    /* START reaches the child through NDIS's FDO: the next location (NdisIForwardIrpAndWait), NDIS's own above it. */
    assert(ndis_bus_host_child_start(&host) && r26_host_drive(0,id)==0 && host.state==NDIS_BUS_HOST_READY);
    assert(dv.child_starts==1 && dv.start_device==dv.child && dv.start_stacks==c_stack+1 && dv.start_location==dv.start_stacks-1);
    /* FILTER was skipped down (NDIS's own location), the post-start pass ran on the child: capabilities again,
     * device state (NDIS's handler first succeeds it with the adapter's PnPFlags, none; the bus driver leaves
     * it), BusRelations (none). */
    const struct ndis_bus_child *c=&host.bus.child[0];
    assert(dv.filters==1 && dv.caps==2 && dv.child_states==1 && dv.child_relations==1 && c->started && !c->problem &&
           c->state_ok && !c->device_state &&
           c->capabilities_ok && !c->grandchildren && ns.child_resources);
    assert(ndis_bus_host_remove(&host) && !r.device_child && r26_remove_drive(0)==0 && dv.removes==2);
    /* The child's device state: DONT_DISPLAY_IN_UI|NOT_DISABLEABLE kept, no problem; a grandchild counted and released. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.child_state=0x22;dv.grandchild=true;
    assert(r26_host_up(0,id)==0 && c->state_ok && c->device_state==0x22 && !c->problem && c->grandchildren==1 && ndis_host_live(&h));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* PNP_DEVICE_FAILED after START: CM_PROB_FAILED_POST_START, the bus running, NDIS detached. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.child_state=NDIS_PNP_DEVICE_FAILED;
    assert(r26_host_up(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==43 &&
           !strcmp(host.child_reason,"post-start-device-state") && !r.device_child && ndis_host_live(&h));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* DISABLED and REMOVED states: CM_PROB_HARDWARE_DISABLED, CM_PROB_DEVICE_NOT_THERE; a requirements change alone is no problem. */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_DISABLED|NDIS_PNP_DEVICE_FAILED;assert(r26_host_up(0,id)==-ENODEV && host.child_problem==29);
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_REMOVED;assert(r26_host_up(0,id)==-ENODEV && host.child_problem==24);
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED|NDIS_PNP_DEVICE_FAILED;
    assert(r26_host_up(0,id)==0 && host.state==NDIS_BUS_HOST_READY);
    /* The bus device's own state after its START: FAILED fails the bus (CM_PROB_FAILED_POST_START), no BusRelations. */
    r26_host_setup("nvnetbus");dv.bus_state=NDIS_PNP_DEVICE_FAILED;
    assert(r26_host_drive(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_PROBLEM && host.problem==43 && !host.bus.children && ndis_host_live(&h));
    /* A failed START of the child keeps the bus: CM_PROB_FAILED_START. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.child_start_fail=true;
    assert(r26_host_up(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==10 && ndis_host_live(&h));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && dv.removes==2);
    /* The miniport's DriverEntry fails before AddDevice: the child's problem, the bus running. */
    r26_host_setup("nvnetbus");assert(r26_host_drive(0,id)==0);
    assert(ndis_bus_host_child_failed(&host,37,"driver-entry-failed") && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==37);
    assert(!ndis_bus_host_child_failed(&host,10,"again") && ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* MiniportInitialize fails after START: the child's problem, NDIS detached. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r26_host_up(0,id)==0 && r.device_child);
    assert(ndis_bus_host_child_failed(&host,10,"initialize-failed") && !r.device_child && host.state==NDIS_BUS_HOST_CHILD_PROBLEM);
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* IoGetDeviceProperty on the bound child: its devnode (IDs, boot configuration, enumerator, removal policy)
     * and Setup's values for the installed child package; the bus information and Address it lacks. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.describe=true;assert(r26_host_up(0,id)==0);
    services.child.name="NVIDIA nForce Networking Controller";services.child.class_name="Net";
    services.child.class_guid="{4D36E972-E325-11CE-BFC1-08002BE10318}";
    uint8_t data[1024];uint32_t result=0;
    assert(!r21_property(dv.child,0,1024,data,&result) && r21_wide_is(data,"NVIDIA nForce Networking Controller"));
    assert(!r21_property(dv.child,1,1024,data,&result) && r21_wide_is(data,R25_GUID "\\NVNET_DEV00DF"));
    assert(r21_property(dv.child,2,1024,data,&result)==0xc0000034u);                       /* no compatible IDs reported */
    assert(!r21_property(dv.child,3,1024,data,&result) && result==sizeof(boot) && !memcmp(data,boot,sizeof(boot)));
    assert(r21_property(dv.child,4,1024,data,&result)==0xc00000bbu);                       /* round 29: STATUS_NOT_SUPPORTED as XP */
    assert(!r21_property(dv.child,5,1024,data,&result) && r21_wide_is(data,"Net"));
    assert(!r21_property(dv.child,7,1024,data,&result) && r21_wide_is(data,"{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000"));
    assert(!r21_property(dv.child,11,1024,data,&result) && result==2);
    assert(!r21_property(dv.child,15,1024,data,&result) && r21_wide_is(data,R25_GUID));
    assert(!r21_property(dv.child,19,1024,data,&result) && pe_u32(data)==2);                 /* Removable: orderly removal */
    assert(r21_property(dv.child,10,1024,data,&result)==0xc0000034u && r21_property(dv.child,13,1024,data,&result)==0xc0000034u &&
           r21_property(dv.child,16,1024,data,&result)==0xc0000034u && r21_property(dv.child,9,1024,data,&result)==0xc0000034u);
    assert(r21_property(dv.child,1,4,data,&result)==0xc0000023u && result>4);              /* STATUS_BUFFER_TOO_SMALL */
    /* Without a child package's values: the bus driver's description; after NDIS left, no devnode. */
    services.child.name=0;assert(!r21_property(dv.child,0,1024,data,&result) && r21_wide_is(data,"NVIDIA nForce Networking Controller"));
    assert(ndis_bus_host_remove(&host) && r21_property(dv.child,0,1024,data,&result)==0xc0000010u && ndis_host_live(&h));
    assert(r26_remove_drive(0)==0);
    /* A bus alone (no child package): enumerated, every child without a driver, removed in order. */
    r26_host_setup("nvnetbus");dv.unload=true;
    assert(r26_host_drive(0,NULL)==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.child==NDIS_BUS_NO_CHILD &&
           !strcmp(host.child_reason,"no-driver-installed") && host.child_problem==28 && host.bus.children==1);
    assert(r26_host_drive(0,"")==0 && ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && dv.unloads==1 && dv.removes==2);
    rb=&bus;
    printf("PASS NT round 27 bus order: enumeration before the child's driver, NDIS's AddDevice attaching its FDO, START "
           "forwarded through it to the next location, FILTER skipped down, PiStartDeviceFinal's capabilities/device-state/"
           "BusRelations pass on the bus and the child, DONT_DISPLAY/NOT_DISABLEABLE kept, post-start FAILED/DISABLED/"
           "REMOVED problems, child problems (conflict, failed START, DriverEntry, MiniportInitialize) keeping the bus "
           "running, IoGetDeviceProperty on the bound child (devnode and Setup values), a bus without a child package\n");
}
/* fx-ndis round 28 (lead decision 3): the queued removal of a child whose post-start state gave it a problem. */
static void round28_bus(void)
{
    static uint8_t boot[52];memset(boot,0,sizeof(boot));
    r26_le32(boot,1);r26_le32(boot+4,5);r26_le16(boot+12,1);r26_le16(boot+14,1);r26_le32(boot+16,2);
    boot[20]=1;boot[21]=1;r26_le16(boot+22,1);r26_le32(boot+24,0x3000);r26_le32(boot+32,0x20);
    boot[36]=2;boot[37]=3;r26_le32(boot+40,11);r26_le32(boot+44,11);r26_le32(boot+48,0xffffffffu);
    const char *id="{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF";
    const struct ndis_bus_child *c=&host.bus.child[0];
    /* FAILED after START: QUERY_REMOVE, RemovalRelations (none), REMOVE to the child's stack through NDIS's FDO;
     * NDIS leaves it, the lists are freed, the devnode keeps its problem (code 43) and is not sent IRPs again. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);dv.child_state=NDIS_PNP_DEVICE_FAILED;
    unsigned allocations=r.allocation_count;
    assert(r26_host_up(0,id)==-ENODEV && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==43 && ndis_host_live(&h));
    assert(!strcmp(dv.seq,"qr") && dv.removal_queries==1 && c->stack_removed && !c->removal_vetoed && !c->started && !c->raw &&
           !c->translated && !c->removal_relations && !r.device_child && !services.child.pdo);
    (void)allocations;
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && dv.removes==2 && dv.query_removes==2 && !strcmp(dv.seq,"qr"));
    /* DISABLED and REMOVED (codes 29, 24) are removed alike. */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_DISABLED;
    assert(r26_host_up(0,id)==-ENODEV && host.child_problem==29 && c->stack_removed && !strcmp(dv.seq,"qr"));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_REMOVED;
    assert(r26_host_up(0,id)==-ENODEV && host.child_problem==24 && c->stack_removed);
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* NOT_DISABLEABLE: "Removal not allowed": no IRP, the stack stays; the bus removal later removes it. */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_FAILED|NDIS_PNP_DEVICE_NOT_DISABLEABLE;
    assert(r26_host_up(0,id)==-ENODEV && host.child_problem==43 && !dv.seqn && c->removal_vetoed && !c->stack_removed && !r.device_child);
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && !strcmp(dv.seq,"qr"));
    /* The child vetoes QUERY_REMOVE: CANCEL_REMOVE to it (NDIS forwards it with NdisIForwardIrpAndWait: the next
     * location), the stack kept with its problem. */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_FAILED;dv.child_veto=true;
    uint8_t stacks=0;
    assert(r26_host_up(0,id)==-ENODEV && host.child_problem==43 && !strcmp(dv.seq,"qc") && c->removal_vetoed && !c->stack_removed);
    assert(rd(0,dv.child+0x30,&stacks,1) && dv.cancel_location==stacks);   /* the child's stack plus NDIS's, minus NDIS's own */
    dv.child_veto=false;assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* A removal relation: queried after the child, removed before it (its reference dropped). */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_FAILED;dv.removal_relation=true;
    assert(r26_host_up(0,id)==-ENODEV && !strcmp(dv.seq,"qQRr") && c->removal_relations==1 && c->stack_removed && !host.bus.removals);
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* The relation vetoes: CANCEL_REMOVE to it, then to the child; nothing removed. */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_FAILED;dv.removal_relation=true;dv.relation_veto=true;
    assert(r26_host_up(0,id)==-ENODEV && !strcmp(dv.seq,"qQCc") && c->removal_vetoed && !c->stack_removed && !host.bus.removals);
    /* Round 33 (decision 3a): the bus removal queries the child's removal
     * relations too, and the relation's veto stops it; without it the
     * removal goes through. */
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==-EBUSY && !host.bus.target_count);
    dv.relation_veto=false;assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* A REMOVE that never completes is a hang: the host stops (a contained fault). */
    r26_host_setup("nvnetbus");dv.child_state=NDIS_PNP_DEVICE_FAILED;
    assert(r26_host_drive(0,id)==0 && ndis_bus_host_attach(&host) && ndis_bus_host_child_start(&host));
    for(unsigned i=0;i<64 && host.bus.phase!=NDIS_BUS_CHILD_REMOVAL;i++) { (void)ndis_bus_host_poll(&host,0,id);r25_run(); }
    assert(host.bus.phase==NDIS_BUS_CHILD_REMOVAL);dv.hang=true;
    assert(ndis_bus_host_poll(&host,0,id)==-EAGAIN && ndis_bus_host_poll(&host,NDIS_BUS_CALL_US,id)==-EIO && !ndis_host_live(&h));
    /* Round 29 (lead decision 3): DevicePropertyBootConfigurationTranslated answers STATUS_NOT_SUPPORTED as
     * Windows XP does, with or without a translation; the raw property is unchanged and the host keeps running. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r26_host_up(0,id)==0);
    uint8_t data[1024];uint32_t result=0;
    assert(!r21_property(dv.child,3,1024,data,&result) && result==sizeof(boot) && !memcmp(data,boot,sizeof(boot)));
    assert(r21_property(dv.child,4,1024,data,&result)==0xc00000bbu && ndis_host_live(&h));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    static uint8_t high[52];memcpy(high,boot,sizeof(high));r26_le32(high+40,16);r26_le32(high+44,16);
    r26_host_setup("nvnetbus");dv.boot=high;dv.boot_bytes=sizeof(high);assert(r26_host_drive(0,id)==0 && ndis_bus_host_attach(&host));
    assert(!r21_property(dv.child,3,1024,data,&result) && result==sizeof(high) &&
           r21_property(dv.child,4,1024,data,&result)==0xc00000bbu && ndis_host_live(&h));
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* ndis_pnp_translate over two full descriptors and a device-specific block. */
    static uint8_t two[4+16+16+16+16+16+16+16+8];memset(two,0,sizeof(two));
    r26_le32(two,2);
    r26_le32(two+4,5);r26_le16(two+12,1);r26_le16(two+14,1);r26_le32(two+16,2);           /* PCI: an interrupt, device-specific 8 */
    two[20]=2;r26_le32(two+24,5);r26_le32(two+28,5);r26_le32(two+32,1);
    two[36]=5;r26_le32(two+40,8);
    uint32_t second=4+16+16+16+8;
    r26_le32(two+second,1);r26_le16(two+second+8,1);r26_le16(two+second+10,1);r26_le32(two+second+12,1);   /* Isa: line 3 */
    two[second+16]=2;r26_le32(two+second+20,3);r26_le32(two+second+24,3);
    uint8_t moved[sizeof(two)];uint32_t total=0;assert(ndis_pnp_cm_valid(two,second+32,&total) && total==second+32);
    assert(ndis_pnp_translate(two,total,moved) && pe_u32(moved+28)==0x35 && pe_u32(moved+24)==22 &&
           pe_u32(moved+second+20)==24 && pe_u32(moved+second+24)==0x33 && !memcmp(moved+52,two+52,8));
    assert(!ndis_pnp_translate(two,total-1,moved) && !ndis_pnp_translate(0,total,moved));
    /* Re-enumeration (IoInvalidateDeviceRelations(BusRelations) after START). Nothing pending: idle. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r26_host_up(0,id)==0);
    assert(ndis_bus_host_service(&host,0)==0 && !dv.bus_relations);
    /* A second child appears: its devnode queries; the bound child's extra reference released; no IRP to it. */
    uint32_t iv[2]={r21_pdo,0};assert(nt_op(R23_INVALIDATE,iv,2)==0 && (services.relations&1u));
    dv.add_second=true;dv.seqn=0;dv.seq[0]=0;unsigned ids=dv.ids;
    for(unsigned i=0;i<64 && ndis_bus_host_service(&host,0)==-EAGAIN;i++) r25_run();
    assert(!host.reenumerating && !(services.relations&1u) && dv.bus_relations==1 && host.bus.children==2 && dv.ids==ids &&
           !strcmp((const char *)host.bus.child[1].device_id,R25_GUID "\\NVNET_SECOND") && host.bus.child[1].instance_ok &&
           !host.bus.child[0].gone && host.state==NDIS_BUS_HOST_READY && r.device_child==dv.child && !dv.seqn);
    /* The second child vanishes: a surprise removal (SURPRISE_REMOVAL, REMOVE), its reference dropped. */
    dv.add_second=false;assert(nt_op(R23_INVALIDATE,iv,2)==0);
    for(unsigned i=0;i<64 && ndis_bus_host_service(&host,0)==-EAGAIN;i++) r25_run();
    assert(!strcmp(dv.seq,"SX") && host.bus.child[1].removed && host.bus.child[1].problem==24 && !host.child_gone && ndis_host_live(&h));
    /* The bound child vanishes: no IRP while NDIS is bound; the host is told (child_gone); the bus removal
     * then sends SURPRISE_REMOVAL and REMOVE to it (no QUERY_REMOVE). */
    dv.drop_child=true;assert(nt_op(R23_INVALIDATE,iv,2)==0);
    for(unsigned i=0;i<64 && ndis_bus_host_service(&host,0)==-EAGAIN;i++) r25_run();
    assert(host.child_gone && host.bus.child[0].gone && !host.bus.child[0].removed && !strcmp(dv.seq,"SX"));
    unsigned queries=dv.query_removes;
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && !strcmp(dv.seq,"SXsr") && dv.query_removes==queries+1);
    /* A bus without a bound child re-enumerates too; a failed BusRelations query changes nothing. */
    r26_host_setup("nvnetbus");assert(r26_host_drive(0,NULL)==0 && host.child==NDIS_BUS_NO_CHILD);
    dv.bad_relations=false;assert(nt_op(R23_INVALIDATE,iv,2)==0);dv.drop_child=true;dv.seqn=0;dv.seq[0]=0;
    for(unsigned i=0;i<64 && ndis_bus_host_service(&host,0)==-EAGAIN;i++) r25_run();
    assert(!strcmp(dv.seq,"sr") && host.bus.child[0].removed && !host.child_gone);   /* no driver bound: removed at once */
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0);
    /* Round 30 (lead decision 5): no fixed number of children per bus:
     * seven more PDOs appear; each becomes a devnode with its own queries,
     * the table grows with them and goes back at the next start. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r26_host_up(0,id)==0);
    dv.extra=7;assert(nt_op(R23_INVALIDATE,iv,2)==0);
    for(unsigned i=0;i<256 && ndis_bus_host_service(&host,0)==-EAGAIN;i++) r25_run();
    assert(host.bus.children==8 && host.bus.capacity>=8 && host.state==NDIS_BUS_HOST_READY && ndis_host_live(&h));
    for(unsigned k=1;k<8;k++) assert(host.bus.child[k].instance_ok && !strcmp(host.bus.child[k].instance_id,(char[]){'2',(char)('0'+k-1),0}) &&
                                     !host.bus.child[k].gone && !host.bus.child[k].removed);
    assert(ndis_bus_host_remove(&host) && r26_remove_drive(0)==0 && r30_bus_blocks>=1);
    ndis_bus_release(&host.bus);assert(host.bus.capacity==0 && !host.bus.child);
    /* A re-enumeration that hangs is a contained fault. */
    r26_host_setup("nvnetbus");dv.boot=boot;dv.boot_bytes=sizeof(boot);assert(r26_host_up(0,id)==0);
    assert(nt_op(R23_INVALIDATE,iv,2)==0);dv.hang=true;
    assert(ndis_bus_host_service(&host,0)==-EAGAIN && ndis_bus_host_service(&host,NDIS_BUS_CALL_US)==-EIO && !ndis_host_live(&h) &&
           host.state==NDIS_BUS_HOST_FAILED);
    rb=&bus;
    printf("PASS NT round 28 queued child removal: post-start FAILED/DISABLED/REMOVED removed at once (QUERY_REMOVE, "
           "RemovalRelations, REMOVE through NDIS's FDO, the devnode's reference dropped, no IRP again at the bus removal), "
           "NOT_DISABLEABLE kept, a child or relation veto cancelled on every device queried, a REMOVE hang contained; the translated boot configuration (HAL translation, none without one); re-enumeration after "
           "IoInvalidateDeviceRelations (a new child initialized, a vanished one surprise-removed, the bound child's loss deferred "
           "to the bus removal and told to the host, a hang contained); round 30: eight children, past the old cap of four, "
           "in a table that grows with the bus's report\n");
}
#include "tests/host/ndis/r32_bus_tree.inc"   /* fx-ndis round 32: the devnode tree */
#include "tests/host/ndis/r33b_bus.inc"       /* fx-ndis round 33 (agent B): removal order, selection, in place */
static void round23_nt_services(void)
{
    unsigned faults=0;
    round23_interrupt_dma(&faults);
    round23_registry(&faults);
    round24_registry();
    round23_bus(&faults);
    round25_bus(&faults);
    round26_bus(&faults);
    round26_host(&faults);
    round27_bus(&faults);
    round28_bus();
    round32_bus_tree(&faults);
    round32h_bus_walk();
    round33b_bus();                         /* fx-ndis round 33 (agent B) */
    printf("PASS NT round 23 nvnetbus.sys: IoCreateDevice/IoDeleteDevice (deferred while referenced), IoAttachDeviceToDeviceStack/"
           "IoDetachDevice, IoGetAttachedDeviceReference, IofCallDriver into a driver's MajorFunction, PCI PDO START/QUERY_CAPABILITIES/"
           "power, PoRequestPowerIrp with PoCallDriver and the CompletionFunction, PoSetPowerState, device interfaces, "
           "IoInvalidateDeviceRelations, MmProbeAndLockPages/MmUnlockPages, swprintf, IoCancelIrp calling the cancel routine\n");
    printf("PASS NT round 23: IoConnectInterrupt/IoDisconnectInterrupt (KINTERRUPT, the host's line only, IRQL and processor rules), "
           "IoGetDmaAdapter and DMA_OPERATIONS (common buffers, IoMapTransfer, AllocateAdapterChannel and GetScatterGatherList "
           "through the callback loop), ZwCreateKey/ZwSetValueKey on the written store, RtlQueryRegistryValues (DIRECT, SUBKEY/TOPKEY, "
           "REG_MULTI_SZ, defaults, QueryRoutine calls, NOVALUE, enumeration); %u contained faults\n",faults);
}
/* ---- fx-ndis round 30 (lead decisions 3 and 4, ANS stage (a)): the
 * physical miniport's upper edge feeding the binding engine, and an IM
 * instance's virtual miniport as the second adapter model under the netif.
 * The model driver follows the DDK passthru sample's shape: its protocol
 * edge opens the physical adapter and asks for its instance; its virtual
 * miniport forwards requests and sends below and indications above with its
 * own packet descriptors chained to the same buffers. Synthetic; no vendor
 * code. */
#include "src/kernel/ndis/upper.h"
static struct ndis_binding r30e;
static struct ndis_upper r30u;
enum { P_BIND=0x400,P_UNBIND=0x410,P_PNP=0x420,P_CLOSE_COMPLETE=0x430,P_SEND_COMPLETE=0x440,P_TRANSFER_COMPLETE=0x450,
       P_RESET_COMPLETE=0x460,P_REQUEST_COMPLETE=0x470,P_RECEIVE=0x480,P_RECEIVE_COMPLETE=0x490,P_STATUS=0x4a0,
       P_STATUS_COMPLETE=0x4b0,P_RECEIVE_PACKET=0x4c0,P_OPEN_COMPLETE=0x4d0,
       V_INIT=0x500,V_HALT=0x510,V_QUERY=0x520,V_SET=0x530,V_RESET=0x540,V_SEND=0x550,V_RETURN=0x560 };
#define R30(k) (0x100000u+(k))
static const char r30_physical[]="\\Device\\{00000000-0000-8000-8000-000000000001}";
static uint32_t r30_protocol,r30_im,r30_binding,r30_vname,r30_media,r30_context;
static unsigned r30_binds,r30_unbinds,r30_receive_packets,r30_receives,r30_receive_completes,r30_send_completes,r30_request_completes;
static unsigned r30_statuses,r30_status_completes,r30_reset_completes,r30_vinits,r30_vhalts,r30_vreturns,r30_close_completes;
static uint32_t r30_last_status,r30_status_seen[8];static unsigned r30_status_count;
static bool r30_forward=true,r30_fail_vinit,r30_plain;
static unsigned r30_config_checked;
/* The virtual request the IM forwarded below: its NDIS_REQUEST and the
 * virtual miniport's BytesWritten/BytesNeeded pointers. */
static uint32_t r30_request,r30_written,r30_needed;static bool r30_request_set;
/* IM packets above/below and the packets they stand for. */
static struct { uint32_t mine,original;bool live,up; } r30_map[16];
static uint32_t r30_wide(const char *text)
{
    unsigned n=(unsigned)strlen(text);uint32_t at=ndis_nt_pool(&r,0,8+2*n+2,1);assert(at);
    struct ndis_nt_string str={(uint16_t)(2*n),(uint16_t)(2*n+2),at+8};assert(wr(0,at,&str,8));
    for(unsigned i=0;i<n;i++) { uint16_t c=(uint8_t)text[i];assert(wr(0,at+8+2*i,&c,2)); }
    return at;
}
static bool r30_named(uint32_t string,const char *text)
{
    struct ndis_nt_string str;assert(rd(0,string,&str,8));
    if(str.length!=2*strlen(text)) return false;
    for(unsigned i=0;i<str.length/2u;i++) { uint16_t c;assert(rd(0,str.buffer+2*i,&c,2));if(c!=(uint8_t)text[i]) return false; }
    return true;
}
static struct ndis_miniport *r30_virtual(void) { return r30u.instance[0]; }
static uint32_t r30_vhandle(void) { assert(r30_virtual());return r30_virtual()->adapter; }
static uint32_t r30_word(uint32_t at) { uint32_t v;assert(rd(0,at,&v,4));return v; }
static void r30_put(uint32_t at,uint32_t v) { assert(wr(0,at,&v,4)); }
/* A descriptor of the IM's own, chained to another packet's buffers. */
static uint32_t r30_repacket(struct ndis_miniport *owner,uint32_t original,uint32_t status,bool up)
{
    struct ndis_packet32 o;assert(rd(0,original,&o,sizeof(o)));
    uint32_t mine=ndis_mp_packet_alloc(owner,0,16);assert(mine);
    struct ndis_packet32 p={.head=o.head,.tail=o.tail,.oob=72,.packet_flags=0xc0,.status=status};
    assert(wr(0,mine,&p,sizeof(p)));
    unsigned i=0;while(i<16 && r30_map[i].live) i++;assert(i<16);
    r30_map[i].mine=mine;r30_map[i].original=original;r30_map[i].live=true;r30_map[i].up=up;return mine;
}
static uint32_t r30_unmap(uint32_t mine)
{
    for(unsigned i=0;i<16;i++) if(r30_map[i].live && r30_map[i].mine==mine) {
        r30_map[i].live=false;uint32_t original=r30_map[i].original;assert(ndis_nt_free(&r,mine));return original;
    }
    assert(!"unknown IM packet");return 0;
}
static uint32_t r30_forward_request(uint32_t *a,bool set)
{
    /* MiniportQuery/SetInformation(Context, Oid, Buffer, Length, Written/Read, Needed) */
    struct ndis_request32 q={.type=set?1u:0u,.oid=a[1],.buffer=a[2],.length=a[3]};
    if(!r30_request) { r30_request=ndis_nt_pool(&r,0,sizeof(q),1);assert(r30_request); }
    assert(wr(0,r30_request,&q,sizeof(q)));
    r30_written=a[4];r30_needed=a[5];r30_request_set=set;
    uint32_t status=ndis_nt_pool(&r,0,4,1),v[3]={status,r30_binding,r30_request};
    assert(!svc(NDIS_OP_NdisRequest,v,3));
    uint32_t result=r30_word(status);assert(ndis_nt_free(&r,status));
    return result;
}
static bool r30_execute(uint32_t fn,uint32_t *a,uint32_t *result)
{
    switch(fn-0x100000u) {
    case P_BIND: {
        r30_binds++;assert(r30_named(a[2],r30_physical));
        uint32_t out=ndis_nt_pool(&r,0,16,1);assert(out);
        uint32_t v[11]={out,out+4,out+8,out+12,r30_media,1,r30_protocol,0xc0de,a[2],0,0};
        assert(!svc(NDIS_OP_NdisOpenAdapter,v,11) && r30_word(out)==NDIS_SUCCESS && r30_word(out+12)==0);
        r30_binding=r30_word(out+8);assert(ndis_nt_free(&r,out));
        if(!r30_plain) {
            /* Round 30 (lead decision 1): SystemSpecific1 is the per-binding
             * key, Services\ANSP\Parameters\Adapters\<adapter>, served from
             * the protocol package's "binding/<adapter>" values. */
            assert(r30_named(a[3],"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\ANSP\\Parameters\\Adapters\\{00000000-0000-8000-8000-000000000001}"));
            uint32_t buf=ndis_nt_pool(&r,0,512,1),o=ndis_nt_pool(&r,0,8,1),c[3]={o,o+4,a[3]},value[3];
            assert(!svc(NDIS_OP_NdisOpenProtocolConfiguration,c,3) && r30_word(o)==NDIS_SUCCESS);
            uint32_t handle=r30_word(o+4);
            assert(config_read_as(buf,handle,"TeamMode",0,value)==NDIS_SUCCESS && value[1]==3);
            assert(config_read_as(buf,handle,"Mode",0,value)==NDIS_FAILURE);               /* the adapter view's value */
            uint32_t vlan=config_child(buf,handle,"VLAN",NDIS_SUCCESS);
            assert(config_read_as(buf,vlan,"VlanId",0,value)==NDIS_SUCCESS && value[1]==12);
            assert(!svc(NDIS_OP_NdisCloseConfiguration,&vlan,1) && !svc(NDIS_OP_NdisCloseConfiguration,&handle,1));
            uint32_t other=r30_wide("\\Registry\\Machine\\System\\CurrentControlSet\\Services\\ANSP\\Parameters\\Adapters\\{NOT-AN-ADAPTER}");
            c[2]=other;assert(!svc(NDIS_OP_NdisOpenProtocolConfiguration,c,3) && r30_word(o)==NDIS_FAILURE);
            assert(ndis_nt_free(&r,buf) && ndis_nt_free(&r,o));r30_config_checked++;
        }
        if(!r30_plain) { uint32_t i[3]={r30_im,r30_vname,r30_context};assert(svc(NDIS_OP_NdisIMInitializeDeviceInstanceEx,i,3)==NDIS_SUCCESS); }
        r30_put(a[0],NDIS_SUCCESS);return true;
    }
    case P_UNBIND: {
        r30_unbinds++;assert(a[1]==0xc0de);
        if(!r30_plain && r30_virtual() && r30_virtual()->state==NDIS_MP_RUNNING) {
            uint32_t v[1]={r30_vhandle()};assert(svc(NDIS_OP_NdisIMDeInitializeDeviceInstance,v,1)==NDIS_SUCCESS);
        }
        uint32_t v[2]={a[0],r30_binding};assert(!svc(NDIS_OP_NdisCloseAdapter,v,2));
        assert(r30_word(a[0])==NDIS_SUCCESS || r30_word(a[0])==NDIS_PENDING);
        if(r30_word(a[0])==NDIS_PENDING) r30_put(a[0],NDIS_SUCCESS);   /* ProtocolCloseAdapterComplete finishes it */
        return true;
    }
    case P_PNP:*result=NDIS_SUCCESS;return true;
    case P_CLOSE_COMPLETE:r30_close_completes++;return true;
    case P_OPEN_COMPLETE:case P_TRANSFER_COMPLETE:return true;
    case P_RESET_COMPLETE:r30_reset_completes++;r30_last_status=a[1];return true;
    case P_REQUEST_COMPLETE: {
        r30_request_completes++;assert(a[1]==r30_request);
        if(r30_plain) { r30_last_status=a[2];return true; }
        struct ndis_request32 q;assert(rd(0,r30_request,&q,sizeof(q)));
        r30_put(r30_written,q.done);r30_put(r30_needed,q.needed);
        uint32_t v[2]={r30_vhandle(),a[2]};
        assert(!svc(r30_request_set?NDIS_OP_NdisMSetInformationComplete:NDIS_OP_NdisMQueryInformationComplete,v,2));
        return true;
    }
    case P_SEND_COMPLETE: {
        r30_send_completes++;
        if(r30_plain) return true;
        uint32_t original=r30_unmap(a[1]),v[3]={r30_vhandle(),original,a[2]};
        assert(!svc(NDIS_OP_NdisMSendComplete,v,3));return true;
    }
    case P_RECEIVE_PACKET: {
        r30_receive_packets++;
        if(r30_plain || !r30_forward) { *result=0;return true; }
        uint32_t mine=r30_repacket(r30_virtual(),a[1],NDIS_SUCCESS,true),array=ndis_nt_pool(&r,0,4,1);
        r30_put(array,mine);uint32_t v[3]={r30_vhandle(),array,1};
        assert(!svc(NDIS_OP_NdisMIndicateReceivePacket,v,3));assert(ndis_nt_free(&r,array));
        *result=1;return true;                                   /* one NdisReturnPackets to come */
    }
    case P_RECEIVE: {
        r30_receives++;assert(a[3]==14);uint8_t hdr[14];assert(rd(0,a[2],hdr,14) && hdr[12]==8);
        *result=NDIS_SUCCESS;return true;
    }
    case P_RECEIVE_COMPLETE:r30_receive_completes++;return true;
    case P_STATUS: {
        r30_statuses++;if(r30_status_count<8) r30_status_seen[r30_status_count++]=a[1];
        if(!r30_plain && r30_virtual() && r30_virtual()->state==NDIS_MP_RUNNING &&
           (a[1]==0x4001000bu || a[1]==0x4001000cu)) {
            uint32_t v[4]={r30_vhandle(),a[1],0,0};assert(!svc(NDIS_OP_NdisMIndicateStatus,v,4));
        }
        return true;
    }
    case P_STATUS_COMPLETE: {
        r30_status_completes++;
        if(!r30_plain && r30_virtual() && r30_virtual()->state==NDIS_MP_RUNNING) {
            uint32_t v[1]={r30_vhandle()};assert(!svc(NDIS_OP_NdisMIndicateStatusComplete,v,1));
        }
        return true;
    }
    case V_INIT: {
        r30_vinits++;
        if(r30_fail_vinit) { *result=NDIS_FAILURE;return true; }
        uint32_t context=ndis_nt_pool(&r,0,16,1),g[1]={a[4]};
        /* NdisIMGetDeviceContext inside MiniportInitialize, as passthru. */
        assert(svc(NDIS_OP_NdisIMGetDeviceContext,g,1)==r30_context);
        uint32_t v[5]={a[4],context,0,0x10u|0x20u|0x1u|0x2u|0x40u,0};
        assert(!svc(NDIS_OP_NdisMSetAttributesEx,v,5));r30_put(a[1],0);
        *result=NDIS_SUCCESS;return true;
    }
    case V_HALT:r30_vhalts++;return true;
    case V_QUERY:*result=r30_forward_request(a,false);return true;
    case V_SET:*result=r30_forward_request(a,true);return true;
    case V_RESET:*result=NDIS_SUCCESS;r30_put(a[0],0);return true;
    case V_SEND: {
        /* MiniportSendPackets(Context, PacketArray, Count): each packet goes
         * below as the IM's own descriptor through NdisSend. */
        for(unsigned k=0;k<a[2];k++) {
            uint32_t original=r30_word(a[1]+4*k),mine=r30_repacket(r30_virtual(),original,0,false);
            uint32_t status=ndis_nt_pool(&r,0,4,1),v[3]={status,r30_binding,mine};
            assert(!svc(NDIS_OP_NdisSend,v,3));uint32_t st=r30_word(status);assert(ndis_nt_free(&r,status));
            if(st!=NDIS_PENDING) { (void)r30_unmap(mine);uint32_t c[3]={r30_vhandle(),original,st};assert(!svc(NDIS_OP_NdisMSendComplete,c,3)); }
        }
        return true;
    }
    case V_RETURN: {
        r30_vreturns++;uint32_t original=r30_unmap(a[1]),array=ndis_nt_pool(&r,0,4,1);
        r30_put(array,original);uint32_t v[2]={array,1};
        assert(!svc(NDIS_OP_NdisReturnPackets,v,2));assert(ndis_nt_free(&r,array));return true;
    }
    default:return false;
    }
}
/* ---- engine host operations for the model ---- */
static uint32_t r30_alloc(void *c,uint32_t n) { (void)c;return ndis_nt_pool(&r,0,n,0x30);}
static int r30_free(void *c,uint32_t at) { (void)c;return ndis_nt_free(&r,at); }
static uint64_t r30_now(void *c) { (void)c;return now/10; }
static bool r30_exec(void *c,uint32_t fn) { (void)c;return fn>=0x100000u && fn<0x101000u; }
static void r30_fault(void *c,const char *why) { (void)c;ndis_mp_fault(&mp,why); }
static void r30_record(void *c,const char *w) { (void)c;assert(w); }
static uint32_t r30_send(void *c,unsigned a,uint32_t p) { (void)c;return ndis_upper_send(&r30u,a,p); }
static uint32_t r30_req(void *c,unsigned a,bool set,uint32_t oid,uint32_t b,uint32_t n,uint32_t *d,uint32_t *x)
{ (void)c;return ndis_upper_request(&r30u,a,set,oid,b,n,d,x); }
static uint32_t r30_reset(void *c,unsigned a) { (void)c;return ndis_upper_reset(&r30u,a); }
static void r30_returned(void *c,unsigned a,uint32_t p) { (void)c;ndis_upper_returned(&r30u,a,p); }
static int r30_start(void *c,unsigned i,uint32_t ch,uint32_t n,uint32_t x) { (void)c;return ndis_upper_instance_start(&r30u,i,ch,n,x); }
static int r30_halt(void *c,unsigned i) { (void)c;return ndis_upper_instance_halt(&r30u,i); }
static unsigned r30_models;
static void *r30_model_alloc(void *c,unsigned n) { (void)c;r30_models++;return calloc(1,n); }
static void r30_model_free(void *c,void *p,unsigned n) { (void)c;(void)n;r30_models--;free(p); }
static void r30_tick(void)
{
    ndis_mp_poll(&mp);ndis_upper_poll(&r30u);(void)ndis_bind_poll(&r30e);(void)run_callback();
    ndis_mp_poll(&mp);ndis_upper_poll(&r30u);(void)ndis_bind_poll(&r30e);
}
static void r30_settle(void) { for(unsigned i=0;i<400 && h.state==NDIS_HOST_LIVE;i++) r30_tick(); }
static uint32_t r34_buffer(void *ctx,uint32_t buffer,uint32_t bytes)
{ (void)ctx;return ndis_nt_mdl(&r,buffer,bytes); }
static int r34_buffer_free(void *ctx,uint32_t mdl)
{ (void)ctx;return ndis_nt_free_mdl(&r,mdl); }
static void r30_setup(bool plain)
{
    mp_setup(true);
    r30_binds=r30_unbinds=r30_receive_packets=r30_receives=r30_receive_completes=r30_send_completes=r30_request_completes=0;
    r30_statuses=r30_status_completes=r30_reset_completes=r30_vinits=r30_vhalts=r30_vreturns=r30_close_completes=0;
    r30_status_count=0;r30_forward=true;r30_fail_vinit=false;r30_plain=plain;r30_request=0;r30_im=0;r30_config_checked=0;
    /* The protocol package's record: one adapter-view value and the
     * binding's own values (decision 1's layout). */
    memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=3;
    const char *keys[]={"adapter/","binding/{00000000-0000-8000-8000-000000000001}","binding/{00000000-0000-8000-8000-000000000001}\\VLAN"};
    const char *names[]={"Mode","TeamMode","VlanId"};const uint8_t values[]={7,3,12};
    for(unsigned i=0;i<3;i++) { struct ndp_parameter *q=ndp_parameter_mut(&configuration,i);strcpy(q->key,keys[i]);strcpy(q->name,names[i]);
                                q->type=NDP_DWORD;q->bytes=4;q->data[0]=values[i]; }
    strcpy(configuration.service,"ANSP");ns.parameters=CONFIG;
    memset(r30_map,0,sizeof(r30_map));
    const uint32_t veneers=0x500000;
    struct ndis_bind_ops b={0,rd,wr,r30_alloc,r30_free,r30_now,r30_exec,mp_queue,mp_result,r30_fault,r30_record,
        r30_send,r30_req,r30_reset,r30_returned,r30_start,r30_halt,
        veneers+NDIS_OP_CiukiOpenSend*32u,veneers+NDIS_OP_CiukiOpenSendPackets*32u,veneers+NDIS_OP_CiukiOpenTransferData*32u,
        veneers+NDIS_OP_CiukiOpenReset*32u,veneers+NDIS_OP_CiukiOpenRequest*32u};
    assert(ndis_bind_init(&r30e,&b));r30e.buffers.create=r34_buffer;r30e.buffers.destroy=r34_buffer_free;ns.binding=&r30e;
    struct ndis_mp_ops ops={0,mp_queue,mp_result,mp_irq,mp_link,mp_record};
    struct ndis_upper_ops u={0,r30_model_alloc,r30_model_free};
    assert(ndis_upper_init(&r30u,&r30e,&ns,&mp,&ops,&u,r30_physical) && ns.upper==&r30u);
    r30_settle();
    /* Published once running: adapter 0, an 802.3 adapter protocols can bind. */
    assert(r30u.published && mp.engine_adapter==0 && r30e.adapter[0].running && mp.netif && ndis_upper_netif(&r30u)==&mp);
    r30_media=ndis_nt_pool(&r,0,4,1);r30_put(r30_media,0);
    r30_context=ndis_nt_pool(&r,0,16,1);r30_vname=r30_wide("\\Device\\{ANS-VIRTUAL-0}");
    /* DriverEntry of the model: protocol, layered miniport, association. */
    struct ndis_proto_chars32 pc={.major=5,.open_complete=R30(P_OPEN_COMPLETE),.close_complete=R30(P_CLOSE_COMPLETE),
        .send_complete=R30(P_SEND_COMPLETE),.transfer_complete=R30(P_TRANSFER_COMPLETE),.reset_complete=R30(P_RESET_COMPLETE),
        .request_complete=R30(P_REQUEST_COMPLETE),.receive=R30(P_RECEIVE),.receive_complete=R30(P_RECEIVE_COMPLETE),
        .status=R30(P_STATUS),.status_complete=R30(P_STATUS_COMPLETE),.receive_packet=R30(P_RECEIVE_PACKET),
        .bind=R30(P_BIND),.unbind=R30(P_UNBIND),.pnp=R30(P_PNP)};
    uint32_t name=r30_wide(plain?"PLAIN":"ANSP");struct ndis_nt_string ns8;assert(rd(0,name,&ns8,8));
    pc.name_length=ns8.length;pc.name_maximum=ns8.maximum;pc.name_buffer=ns8.buffer;
    uint32_t chars=ndis_nt_pool(&r,0,108,1),out=ndis_nt_pool(&r,0,8,1);assert(chars && out && wr(0,chars,&pc,108));
    uint32_t v[4]={out,out+4,chars,108};assert(!svc(NDIS_OP_NdisRegisterProtocol,v,4) && r30_word(out)==NDIS_SUCCESS);
    r30_protocol=r30_word(out+4);
    /* Part 9: original service aliases dispatch the Win9x table and
     * ANSI open, while the NT registration in this same host stays NT. */
    {
        uint32_t wire=ndis_nt_pool(&r,0,66,1),ansi=ndis_nt_pool(&r,0,128,1);assert(wire && ansi);
        uint8_t c[66]={3,10};pe_put32(c+62,ansi+8);uint32_t text=ansi+8;
        assert(wr(0,wire,c,66) && wr(0,ansi+4,&text,4) && wr(0,text,"VxdService",11));
        uint32_t saved=ns.component_entry;ns.component_entry=2;
        uint32_t vr[4]={out,out+4,wire,66};assert(!svc(NDIS_OP_CiukiVxdNdisRegisterProtocol,vr,4) && !r30_word(out));
        uint32_t vh=r30_word(out+4);assert(vh && r30e.protocol[1].vxd && r30e.protocol[1].owner==2 && !r30e.protocol[0].vxd);
        text=ansi+32;assert(wr(0,ansi+4,&text,4) && wr(0,text,r30_physical,sizeof(r30_physical)));
        uint32_t vo[11]={wire,wire+4,wire+8,wire+12,r30_media,1,vh,0xface,ansi,0,0};
        assert(!svc(NDIS_OP_CiukiVxdNdisOpenAdapter,vo,11) && !r30_word(wire));uint32_t vb=r30_word(wire+8);
        assert(ndis_bind_vxd_open(&r30e,vb) && r30_word(vb+16)==vb);
        uint32_t packet=ndis_nt_pool(&r,0,320,1);assert(packet);
        uint32_t prefix[8]={0,60,packet+192,packet+192,0,1,0,1},buf[4]={0,packet+224,0,60};
        uint8_t frame[60]={0};frame[12]=8;
        assert(wr(0,packet,prefix,32) && wr(0,packet+192,buf,16) && wr(0,packet+224,frame,60));
        uint32_t send[3]={wire,vb,packet};assert(!svc(NDIS_OP_CiukiVxdNdisSend,send,3) && r30_word(wire)==NDIS_PENDING);
        unsigned sent=0;while(sent<NDIS_BIND_PACKETS && !r30e.sent[sent].live) sent++;assert(sent<NDIS_BIND_PACKETS);
        uint32_t mdl=r30e.sent[sent].mdl;assert(mdl && r30e.sent[sent].lower_packet!=packet);
        uint32_t query[3]={mdl,wire+20,wire+24};assert(!svc(NDIS_OP_NdisQueryBuffer,query,3) && r30_word(wire+24)==60);
        /* Pump only the physical send; ANS's queued Bind cannot run
         * until its layered-miniport registration below is installed. */
        for(unsigned tick=0;tick<8;tick++) { ndis_mp_poll(&mp);(void)run_callback();ndis_mp_poll(&mp); }
        assert(h.state==NDIS_HOST_LIVE && r30e.sent[sent].live);
        assert(ndis_mp_send_complete(&mp,r30e.sent[sent].lower_packet,NDIS_SUCCESS));ndis_mp_poll(&mp);
        assert(h.state==NDIS_HOST_LIVE && !r30e.sent[sent].live);
        assert(ndis_nt_free(&r,packet));
        uint32_t vc[2]={wire,vb};assert(!svc(NDIS_OP_CiukiVxdNdisCloseAdapter,vc,2) && !r30_word(wire));
        vc[1]=vh;assert(!svc(NDIS_OP_CiukiVxdNdisDeregisterProtocol,vc,2) && !r30_word(wire));
        ns.component_entry=saved;assert(ndis_nt_free(&r,wire) && ndis_nt_free(&r,ansi));
    }
    if(plain) return;
    struct ndis_chars32 mc={.major=5,.minor=1,.initialize=R30(V_INIT),.halt=R30(V_HALT),.query=R30(V_QUERY),.set=R30(V_SET),
        .reset=R30(V_RESET),.send_packets=R30(V_SEND),.return_packet=R30(V_RETURN)};
    uint32_t mchars=ndis_nt_pool(&r,0,124,1);assert(mchars && wr(0,mchars,&mc,124));
    uint32_t l[4]={mp.wrapper,mchars,124,out};assert(svc(NDIS_OP_NdisIMRegisterLayeredMiniport,l,4)==NDIS_SUCCESS);
    r30_im=r30_word(out);uint32_t s2[2]={r30_im,r30_protocol};assert(!svc(NDIS_OP_NdisIMAssociateMiniport,s2,2));
    /* The configuration tool created the instance and PnP started it. */
    assert(ndis_bind_instance_add(&r30e,"\\Device\\{ANS-VIRTUAL-0}",0) &&
           ndis_bind_instance_started(&r30e,"\\Device\\{ANS-VIRTUAL-0}",true));
}
static void round30_upper_edge(void)
{
    uint8_t digest[16];memset(digest,0x11,16);char name[NDIS_BIND_NAME];ndis_upper_device_name(name,digest);
    assert(!strcmp(name,"\\Device\\{11111111-1111-8111-9111-111111111111}"));
    r30_setup(false);r30_settle();
    /* Bind, the instance's MiniportInitialize and its startup OIDs, every one
     * forwarded below through NdisRequest to the physical miniport. */
    struct ndis_miniport *v=r30_virtual();
    assert(r30_binds==1 && r30_vinits==1 && v && v->virtual_adapter && v->state==NDIS_MP_RUNNING && r30_config_checked==1);
    assert(r30_request_completes>=10 && !memcmp(v->address,mp.address,6) && v->mtu==1500);
    assert(r30e.instance[0].state==NDIS_IM_RUNNING && r30e.instance[0].adapter==1 && r30e.adapter[1].virtual_adapter);
    assert(v->engine_adapter==1 && ndis_bind_im_device_context(&r30e,v->adapter)==r30_context);
    /* The netif moved to the virtual miniport with the ring cursors. */
    assert(ndis_upper_netif(&r30u)==v && v->netif && !mp.netif && carrier);
    /* Receive: physical packet -> ProtocolReceivePacket -> the IM's packet
     * indicated on the virtual miniport -> netif; returns go back down to
     * MiniportReturnPacket of the physical miniport. */
    uint32_t data=ndis_nt_pool(&r,0,60,1),mdl=ndis_nt_mdl(&r,data,60);
    uint8_t frame[60]={2,0,0,0,0,9};frame[12]=8;assert(wr(0,data,frame,60));
    rx_packet=ndis_mp_packet_alloc(&mp,0,16);
    struct ndis_packet32 p={.head=mdl,.tail=mdl,.oob=72,.packet_flags=0xc0,.status=NDIS_SUCCESS};
    assert(wr(0,rx_packet,&p,sizeof(p)));unsigned before=returned;
    assert(ndis_mp_receive(&mp,&rx_packet,1) && mp.held[0].live);
    r30_settle();
    uint8_t out[NDIS_RING_FRAME];unsigned length;
    assert(ndis_channel_receive(&channel,out,&length)==1 && length==60 && !memcmp(out,frame,60));
    assert(r30_receive_packets==1 && r30_vreturns==1 && returned==before+1 && !mp.held[0].live && r30_receive_completes>=1);
    /* A packet held by protocols cannot be indicated again or freed. */
    assert(ndis_mp_receive(&mp,&rx_packet,1));assert(!ndis_mp_receive(&mp,&rx_packet,1) && h.state==NDIS_HOST_LIVE);
    assert(!ndis_mp_packet_free(&mp,rx_packet));r30_settle();assert(returned==before+2 && ndis_mp_packet_free(&mp,rx_packet));
    assert(ndis_channel_receive(&channel,out,&length)==1 && length==60);   /* the second indication's frame */
    /* A lookahead indication with the whole frame reaches the protocols as a
     * copied RESOURCES packet (ProtocolReceive), and the netif through the
     * virtual miniport is unaffected by the physical one. */
    uint32_t header=ndis_nt_pool(&r,0,60,1);assert(wr(0,header,frame,60));
    assert(ndis_mp_lookahead(&mp,77,header,14,header+14,46,46));r30_settle();
    assert(r30_receives==1 && ndis_channel_receive(&channel,out,&length)==0);
    /* Send: netif -> the virtual miniport's MiniportSendPackets -> NdisSend
     * on the binding -> the physical miniport -> NdisMSendComplete ->
     * ProtocolSendComplete -> NdisMSendComplete on the virtual -> netif. */
    unsigned done_before=completed;uint32_t token;inline_complete=true;send_status=NDIS_PENDING;
    assert(ndis_channel_send(&channel,frame,60,&token)==1);r30_settle();
    assert(r30_send_completes==1 && completed==done_before+1 && !mp.ptx[0].live);
    inline_complete=false;
    /* Status: the physical adapter's media disconnect reaches the IM, which
     * indicates it on its virtual adapter: the netif's link follows the
     * virtual miniport, not the physical one directly. */
    uint32_t s1[4]={mp.adapter,0x4001000cu,0,0},s2[1]={mp.adapter};
    assert(!svc(NDIS_OP_NdisMIndicateStatus,s1,4));assert(!svc(NDIS_OP_NdisMIndicateStatusComplete,s2,1));
    assert(carrier && !mp.carrier);                       /* the physical's own report does not reach the netif */
    r30_settle();assert(!carrier && !v->carrier && r30_statuses>=1 && r30_status_completes>=1);
    s1[1]=0x4001000bu;assert(!svc(NDIS_OP_NdisMIndicateStatus,s1,4));assert(!svc(NDIS_OP_NdisMIndicateStatusComplete,s2,1));
    r30_settle();assert(carrier && v->carrier);
    /* NdisReset from the protocol: RESET_START, the reset, RESET_END, then
     * ProtocolResetComplete (ReactOS MiniReset/MiniResetComplete). */
    r30_status_count=0;uint32_t rs=ndis_nt_pool(&r,0,4,1),rv[2]={rs,r30_binding};
    assert(!svc(NDIS_OP_NdisReset,rv,2) && r30_word(rs)==NDIS_PENDING);
    assert(!svc(NDIS_OP_NdisReset,rv,2) && r30_word(rs)==NDIS_BIND_RESET_IN_PROGRESS);
    r30_settle();
    assert(r30_reset_completes==1 && r30_last_status==NDIS_SUCCESS && mp.state==NDIS_MP_RUNNING);
    assert(r30_status_count>=2 && r30_status_seen[0]==NDIS_STATUS_RESET_START);
    bool end=false;for(unsigned i=0;i<r30_status_count;i++) end|=r30_status_seen[i]==NDIS_STATUS_RESET_END;assert(end);
    /* Nothing is outstanding below; the IM's open keeps the physical
     * adapter busy and nothing binds the virtual adapter (the netif is the
     * host's own binding, not an engine protocol). */
    assert(ndis_mp_protocol_idle(&mp) && !ndis_bind_adapter_quiet(&r30e,0) && ndis_bind_adapter_quiet(&r30e,1));
    /* Stop: the physical halt first unbinds the IM (ProtocolUnbindAdapter
     * -> NdisIMDeInitializeDeviceInstance -> the netif back to the physical
     * miniport -> the virtual MiniportHalt -> NdisCloseAdapter), then halts. */
    for(unsigned i=0;i<400 && mp.state==NDIS_MP_RUNNING;i++) { (void)ndis_mp_halt(&mp);r30_tick(); }
    r30_settle();
    assert(r30_unbinds==1 && r30_vhalts==1 && v->state==NDIS_MP_STOPPED && r30e.instance[0].state==NDIS_IM_CONFIGURED);
    assert(ndis_upper_netif(&r30u)==&mp && mp.state==NDIS_MP_STOPPED && mp.halted && ndis_upper_idle(&r30u));
    assert(ndis_bind_adapter_quiet(&r30e,0) && ndis_bind_idle(&r30e) && h.state==NDIS_HOST_LIVE);
    ndis_upper_release(&r30u);assert(r30_models==0 && !ns.upper);
    puts("PASS NDIS round 30 upper edge: physical adapter published to protocols, IM instance as a second (virtual) miniport, netif handover, receive/return, send/complete, requests, status, protocol reset, per-binding protocol configuration (Services\\<protocol>\\Parameters\\Adapters\\<adapter>), unbind-before-halt teardown");
}
static void round30_containment(void)
{
    /* A failed virtual MiniportInitialize is the instance's problem: the
     * host keeps running and the instance is FAILED. */
    r30_setup(false);r30_fail_vinit=true;r30_settle();
    assert(r30_vinits==1 && r30e.instance[0].state==NDIS_IM_FAILED && h.state==NDIS_HOST_LIVE && mp.netif);
    assert(r30_virtual() && r30_virtual()->init_failed && ndis_upper_netif(&r30u)==&mp);
    ndis_upper_release(&r30u);assert(r30_models==0);
    /* A plain protocol bound beside the netif: the netif keeps its frames
     * and its directed+broadcast filter; the protocol's filter is merged. */
    r30_setup(true);r30_settle();assert(r30_binds==1 && mp.netif);
    uint32_t buffer=ndis_nt_pool(&r,0,4,1);r30_put(buffer,0x20);   /* NDIS_PACKET_TYPE_PROMISCUOUS */
    uint32_t a[6]={0,0x0001010eu,buffer,4,0,0};
    assert(r30_forward_request(a,true)==NDIS_PENDING);
    for(unsigned i=0;i<400 && !r30_request_completes;i++) r30_tick();
    assert(r30_request_completes==1 && r30_last_status==NDIS_SUCCESS);
    assert(r30_word(mp.control_buffer)==0x29u && r30_word(buffer)==0x20u);   /* 0x20 | directed+broadcast (9) */
    /* A protocol send the miniport never completes is a contained hang. */
    send_status=NDIS_PENDING;inline_complete=false;
    uint32_t data=ndis_nt_pool(&r,0,60,1),mdl=ndis_nt_mdl(&r,data,60),packet=ndis_mp_packet_alloc(&mp,0,16);
    struct ndis_packet32 p={.head=mdl,.tail=mdl,.oob=72,.packet_flags=0xc0};assert(wr(0,packet,&p,sizeof(p)));
    uint32_t st=ndis_nt_pool(&r,0,4,1),sv[3]={st,r30_binding,packet};
    assert(!svc(NDIS_OP_NdisSend,sv,3) && r30_word(st)==NDIS_PENDING && mp.ptx[0].live && mp.ptx[0].submitted);
    r30_tick();assert(h.state==NDIS_HOST_LIVE);
    now+=20000000;r30_tick();
    assert(mp.state==NDIS_MP_FAILED && h.state==NDIS_HOST_QUARANTINED);
    ndis_upper_release(&r30u);
    puts("PASS NDIS round 30 upper-edge containment: failed virtual MiniportInitialize kept to the instance, protocol filter merged with the netif's, unanswered protocol send quarantines the host");
}
/* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice and call 108. */
#include "tests/host/ndis/r31_control_device.inc"
/* fx-ndis round 32 (lead decision 2): pended IRPs, cancellation, overlapped I/O. */
#include "tests/host/ndis/r32_control_device.inc"
/* fx-ndis round 32 (teams, round 31 lead decision 1). */
#include "tests/host/ndis/r32_team.inc"
/* fx-ndis round 32 (agent H): team follow-ups. */
#include "tests/host/ndis/r32h_team.inc"
/* fx-ndis round 33 (lead decision 4a, agent C): mixed-driver teams. */
#include "tests/host/ndis/r33c_team.inc"
/* fx-ndis round 32 (agent G): system DMA and the NDIS 4.0 IM context switch. */
#include "tests/host/ndis/r32_sysdma.inc"
/* fx-ndis round 33 (agent B): the deferred NdisIMQueueMiniportCallback path for module code. */
#include "tests/host/ndis/r33b_deferred.inc"
#include "tests/host/ndis/r34_irda.inc"
#include "tests/host/ndis/r34_fullmac_services.inc"
int main(void)
{
    round34_fullmac_services();
    round34_irda();
    round30_upper_edge();round30_containment();round32_team();round32h_member_keys();round32h_first_halt();round32h_member_dma_pdo();round32h_queue_callback();round33c_mixed_team();round33c_member_service();
    round31_register_device();round31_control_containment();
    round32_pended_requests();round32_overlapped();round32_exit_and_containment();
    round32_system_dma();
    round33b_deferred_module();                                          /* fx-ndis round 33 (agent B) */
    legacy_registration();
    functional_admission();power_sleep_test(); census_resolution();refusal_paths();instance_names();configuration_values();round34_isa_configuration();configuration_subkeys();configuration_writes();irp_services();round21_nt_services();round22_nt_services();round23_nt_services();attribute_services();registry_services();shared_async();contiguous_services();wmi_services();per_packet_info();protocol_configuration();round30_component_views();round31_services();configuration_network_address();configuration_faults();original_package_services();list_time_work_services();file_and_packet_stack_services();shared_memory_growth();round19_services();
    mp_setup(false);uint8_t frame[60]={0};frame[12]=8;uint32_t token;
    assert(ndis_channel_send(&channel,frame,14,&token)==1);send_status=NDIS_RESOURCES;tick();assert(mp.tx_blocked && completed==0);
    uint32_t token2;assert(ndis_channel_send(&channel,frame,60,&token2)==1);tick();assert(mp.tx_consumed==1);
    assert(ndis_mp_send_resources(&mp));send_status=NDIS_SUCCESS;tick();assert(completed==1);tick();assert(completed==2);
    send_status=NDIS_PENDING;inline_complete=true;assert(ndis_channel_send(&channel,frame,60,&token)==1);tick();assert(completed==3);
    inline_complete=false;rx();
    assert(ndis_mp_reset(&mp));tick();until_running();
    reset_async=true;assert(ndis_mp_reset(&mp));tick();assert(mp.state==NDIS_MP_RESETTING);
    assert(ndis_mp_reset_complete(&mp,NDIS_SUCCESS,false));tick();assert(mp.state==NDIS_MP_RUNNING);
    assert(ndis_mp_halt(&mp));tick();assert(mp.state==NDIS_MP_STOPPED && mp.halted && mp.driver_object==0x20d000); /* round 25: unload follows */
    mp_setup(true);send_status=NDIS_RESOURCES;
    assert(ndis_channel_send(&channel,frame,60,&token)==1);tick();assert(completed==0 && mp.tx[0].live && !mp.tx_blocked);
    uint32_t packet=mp.tx[0].packet;assert(ndis_mp_send_complete(&mp,packet,NDIS_SUCCESS));
    assert(!ndis_mp_send_complete(&mp,packet,NDIS_SUCCESS));tick();assert(completed==1);
    assert(!ndis_mp_send_resources(&mp));rx();
    /* TransferData is nested before the indication returns; the outer frame
     * remains parked, with its original deadline, through the user callback. */
    uint32_t active;assert(mp_queue(0,NDIS_HOST_DPC,0x100000+DPC,0,0,&active));
    struct ndis_host_event e;assert(ndis_host_take(&h,now/10,&e));
    uint32_t header=ndis_nt_pool(&r,0,14,1),look=ndis_nt_pool(&r,0,4,1);assert(wr(0,header,frame,14));
    assert(ndis_mp_lookahead(&mp,123,header,14,look,4,40));
    struct trap_frame tf={.cs=0x1b,.eip=0x100050,.eflags=0x202,.user_esp=0x20c000};
    assert(ndis_mp_park(&mp,&tf) && ndis_mp_resume(&mp,&tf)==-1);
    assert(run_callback() && ndis_mp_resume(&mp,&tf)==1 && transferred==1);tick();
    assert(!mp.transfer.live && ndis_host_complete(&h,7,active,now/10));
    assert(ndis_channel_send(&channel,frame,60,&token)==1);tick();
    ndis_mp_fault(&mp,"injected-fault");assert(h.state==NDIS_HOST_QUARANTINED && completed==2 && !channel.live);
    ndis_mp_fault(&mp,"duplicate-fault");assert(completed==2);
    free(config_record);
    puts("PASS synthetic NDIS initialize/attributes/IRQ, serialized/deserialized TX/RX, OIDs, reset, halt, TransferData and fault teardown");fflush(stdout);return 0;
}
