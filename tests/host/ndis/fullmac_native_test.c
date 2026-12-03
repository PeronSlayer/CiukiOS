/* SPDX-License-Identifier: GPL-2.0-only
 * Real native bridge/core/rings with an asynchronous foreign-call model.
 * This is host lifecycle evidence, not execution evidence for original VxDs. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/fullmac_native.c"

#define TEST_BASE 0x10000u
#define TEST_BYTES (1024u*1024u)
#define IMAGE_BASE 0x200000u
#define TEST_FN(i) (IMAGE_BASE+0x200u+0x100u*(i))
static uint8_t arena[TEST_BYTES],image_bytes[16384];
static uint32_t arena_next,allocations,stores,serial,mac_handle,adapter_handle,request_fail,activate_status;
static unsigned calls,sends,transfers,tx_done,exits,faults,timers,stall_us,shutdowns,dma_claims,dma_releases;
static bool defer_transfer,refuse_enqueue,irq_busy,protocol_fixture;
static uint32_t short_request;
static unsigned protocol_opens,protocol_closes,protocol_sends,protocol_requests,protocol_resets,protocol_receives,protocol_receive_completes,protocol_statuses;
static uint32_t received_context;
static uint32_t medium_fixture,expected_header=14,expected_payload=46,transfer_binding,transfer_packet,transfer_count;
static unsigned admission_begins,admission_clears;
static struct ndis_native n;
static struct ntimage image;
static struct ndis_channel_shared shared;
static struct { uint32_t token,fn,args[9],result;unsigned argc;enum ndis_host_kind kind;bool live,executed; } call[128];
static int guest_read(void *ctx,uint32_t at,void *out,uint32_t bytes)
{ (void)ctx;if(short_request && at==short_request && bytes>40) return 0;if(at<TEST_BASE || at-TEST_BASE>TEST_BYTES || bytes>TEST_BYTES-(at-TEST_BASE)) return 0;memcpy(out,arena+at-TEST_BASE,bytes);return 1; }
static int guest_write(void *ctx,uint32_t at,const void *in,uint32_t bytes)
{ (void)ctx;if(at<TEST_BASE || at-TEST_BASE>TEST_BYTES || bytes>TEST_BYTES-(at-TEST_BASE)) return 0;memcpy(arena+at-TEST_BASE,in,bytes);return 1; }
static uint32_t g32(uint32_t at) { uint32_t out;assert(guest_read(0,at,&out,4));return out; }
static void w32(uint32_t at,uint32_t in) { assert(guest_write(0,at,&in,4)); }
uint32_t ndis_nt_pool(struct ndis_nt_runtime *r,uint32_t type,uint32_t bytes,uint32_t tag)
{ (void)r;(void)type;(void)tag;bytes=(bytes+15u)&~15u;assert(bytes && bytes<TEST_BYTES-arena_next);uint32_t at=TEST_BASE+arena_next;arena_next+=bytes;allocations++;return at; }
int ndis_nt_free(struct ndis_nt_runtime *r,uint32_t at)
{ (void)r;assert(at>=TEST_BASE && at<TEST_BASE+arena_next && allocations);allocations--;return 1; }
static void *bookkeeping(void *ctx,void *old,uint32_t before,uint32_t bytes)
{ (void)ctx;if(!bytes) { assert(old && before && stores);free(old);stores--;return 0; }assert(!old && !before);void *p=calloc(1,bytes);if(p) stores++;return p; }
bool ndis_host_live(const struct ndis_user_host *h) { return h->state==NDIS_HOST_LIVE; }
struct ntimage *ndis_host_image_at(const struct ndis_user_host *h,uint32_t fn)
{ (void)h;return fn>=IMAGE_BASE && fn<IMAGE_BASE+sizeof(image_bytes)?&image:0; }
bool ntimage_executable(const struct ntimage *im,uint32_t fn)
{ return im==&image && fn>=IMAGE_BASE && fn<IMAGE_BASE+sizeof(image_bytes); }
void ndis_host_stop(struct ndis_user_host *h,const char *why,uint32_t vector,uint32_t eip,uint64_t now)
{ (void)why;(void)vector;(void)eip;(void)now;faults++;h->state=NDIS_HOST_QUARANTINED; }
uint64_t ndis_execution_now(void) { return 1000000; }
void klog(const char *fmt,...) { (void)fmt; }
void ndis_native_device_name(const struct ndis_native *host,char out[NDIS_BIND_NAME])
{ assert(host==&n);strcpy(out,"\\Device\\MODEL"); }
int ndis_native_enqueue(struct ndis_native *host,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint64_t now,uint32_t *token)
{
    assert(host==&n && argc<=9 && now==1000000);if(refuse_enqueue) return 0;
    assert(calls<128);unsigned i=calls++;call[i].token=++serial;call[i].fn=fn;call[i].argc=argc;call[i].kind=kind;call[i].live=true;
    memcpy(call[i].args,args,argc*4u);*token=call[i].token;return 1;
}
static uint32_t service(uint16_t num,const uint32_t *args,unsigned argc)
{ return ndis_fullmac_service(n.ndis.fullmac,num,args,argc); }
static void execute(unsigned i)
{
    uint32_t *a=call[i].args;call[i].executed=true;call[i].result=0;
    if(call[i].fn==IMAGE_BASE+0x1000) {
        uint32_t output=ndis_nt_pool(&n.nt,0,16,0),chars=ndis_nt_pool(&n.nt,0,54,0),text=ndis_nt_pool(&n.nt,0,6,0);
        uint32_t init[4]={output,0,0,0};assert(!service(0x31,init,4));
        uint8_t c[54]={3,0};for(unsigned k=0;k<10;k++) pe_put32(c+6+4*k,TEST_FN(k+1));
        pe_put16(c+46,5);pe_put16(c+48,6);pe_put32(c+50,text);assert(guest_write(0,chars,c,54) && guest_write(0,text,"MODEL",6));
        uint32_t reg[6]={output,output+4,g32(output),0xabcd,chars,54};assert(!service(0x33,reg,6) && !g32(output));mac_handle=g32(output+4);
        assert(ndis_nt_free(&n.nt,output) && ndis_nt_free(&n.nt,chars) && ndis_nt_free(&n.nt,text));
    } else if(call[i].fn==TEST_FN(9)) {
        assert(call[i].argc==3 && a[0]==0xabcd);uint32_t out=ndis_nt_pool(&n.nt,0,4,0);
        uint32_t reg[6]={out,mac_handle,0x76543210,a[1],a[2],0};assert(!service(0x35,reg,6));adapter_handle=g32(out);assert(ndis_nt_free(&n.nt,out));
    } else if(call[i].fn==TEST_FN(1)) {
        assert(call[i].argc==9 && a[4] && a[6]==0x76543210);
        unsigned selected=0;while(selected<a[4] && g32(a[3]+selected*4)!=medium_fixture) selected++;
        assert(selected<a[4]);w32(a[0],0);w32(a[1],0x12345678);w32(a[2],selected);
    } else if(call[i].fn==TEST_FN(6)) {
        struct ndis_request32 r={0};assert(call[i].argc==2 && a[0]==0x12345678 && guest_read(0,a[1],&r,40));
        uint32_t scalar=0;uint8_t mac[]={2,3,4,5,6,7};
        if(r.oid==request_fail) { call[i].result=NDIS_FM_NOT_SUPPORTED;return; }
        if(!r.type) {
            if(r.oid==0x10104) scalar=medium_fixture;
            else if(r.oid==0x10106) scalar=medium_fixture?8170:1500;else if(r.oid==0x10111) scalar=medium_fixture?8192:1514;
            if((r.oid&0x00ffffffu)==0x00010101 || (r.oid&0x00ffffffu)==0x00010102) {
                assert((r.oid>>24)==1+medium_fixture && medium_fixture<=2);assert(guest_write(0,r.buffer,mac,6));
            }
            else w32(r.buffer,scalar);
        } else if(r.oid==0x1010e) assert(g32(r.buffer)==(medium_fixture?0u:9u));
        else { assert(!medium_fixture && r.oid==0x1010f && g32(r.buffer)==1500); }
        r.done=r.length;assert(guest_write(0,a[1],&r,40));
    } else if(call[i].fn==TEST_FN(3)) { assert(a[0]==0x12345678);sends++;call[i].result=NDIS_FM_PENDING; }
    else if(call[i].fn==TEST_FN(4)) {
        assert(call[i].kind==NDIS_HOST_INLINE && call[i].argc==6 && !a[2]);transfers++;
        uint32_t descriptor=g32(a[4]+8),data=g32(descriptor+4);uint8_t bytes[256];memset(bytes,0x5a,sizeof(bytes));
        for(unsigned offset=0;offset<a[3];) { unsigned count=a[3]-offset>sizeof(bytes)?sizeof(bytes):a[3]-offset;
            assert(guest_write(0,data+offset,bytes,count));offset+=count; }
        w32(a[5],a[3]);call[i].result=defer_transfer?NDIS_FM_PENDING:0;
    } else if(call[i].fn==TEST_FN(2)) assert(a[0]==0x12345678);
    else if(call[i].fn==TEST_FN(10)) assert(!service(0x36,&adapter_handle,1));
    else if(call[i].fn==TEST_FN(8)) {
        uint32_t out=ndis_nt_pool(&n.nt,0,4,0),args[]={out,mac_handle};assert(!service(0x34,args,2) && !g32(out));assert(ndis_nt_free(&n.nt,out));
    } else if(call[i].fn==IMAGE_BASE+0x1100) exits++;
    else if(call[i].fn==TEST_FN(11)) { assert(call[i].argc==4 && !a[0] && a[1]==0xabcd && !a[2] && !a[3]);timers++; }
    else if(call[i].fn==TEST_FN(12)) { assert(call[i].argc==1 && a[0]==0xabcd);call[i].result=1; }
    else if(call[i].fn==TEST_FN(13)) { assert(call[i].argc==3 && a[0] && a[1]==0x76543210 && a[2]==5 && ndis_fullmac_has_adapter(n.ndis.fullmac,a[0]));call[i].result=activate_status; }
    else if(call[i].fn==TEST_FN(16)) { assert(call[i].argc==1 && a[0]==0xbeef);shutdowns++; }
    else if(call[i].fn==TEST_FN(30)) { assert(call[i].argc==3 && !a[1] && !a[2]);protocol_opens++; }
    else if(call[i].fn==TEST_FN(31)) { assert(call[i].argc==2 && !a[1]);protocol_closes++; }
    else if(call[i].fn==TEST_FN(32)) { assert(call[i].argc==3 && !a[2]);protocol_sends++; }
    else if(call[i].fn==TEST_FN(33)) { assert(call[i].argc==3 && !a[2]);protocol_requests++; }
    else if(call[i].fn==TEST_FN(34)) { assert(call[i].argc==2 && !a[1]);protocol_resets++; }
    else if(call[i].fn==TEST_FN(35)) {
        assert(call[i].argc==7 && a[3]==expected_header && a[5]==expected_payload && a[6]==expected_payload);
        if(transfer_packet) {
            uint32_t copy[6]={transfer_binding,a[1],1,32,transfer_packet,transfer_count};
            assert(ndis_bind_transfer(&n.binding,copy)==NDIS_FM_SUCCESS && g32(transfer_count)==32);
        }
        received_context=a[0];protocol_receives++;
    }
    else if(call[i].fn==TEST_FN(36)) { assert(call[i].argc==1);protocol_receive_completes++; }
    else if(call[i].fn==TEST_FN(37)) { assert(call[i].argc==4);protocol_statuses++; }
    else if(call[i].fn==TEST_FN(38)) { assert(call[i].argc==1);protocol_statuses++; }
    else if(call[i].fn==TEST_FN(5)) { assert(call[i].argc==1 && a[0]==0x12345678); }
    else assert(0);
}
int ndis_native_take_result(struct ndis_native *host,uint32_t gen,uint32_t token,uint32_t *out)
{
    assert(host==&n && gen==1);
    for(unsigned i=0;i<calls;i++) if(call[i].token==token) {
        assert(call[i].live);
        /* Inline callbacks execute after park/delivery, never during the
         * service which is asking to park its indication continuation. */
        if(call[i].kind==NDIS_HOST_INLINE && !call[i].executed) return 0;
        if(!call[i].executed) execute(i);*out=call[i].result;call[i].live=false;return 1;
    }
    assert(0);return -1;
}
static uint32_t port(void *ctx,unsigned first,unsigned bytes,bool remove)
{ (void)ctx;(void)bytes;(void)remove;return first==0x300?first:0; }
static void wake(void *ctx) { (void)ctx; }
static void tx_complete(void *ctx,uint32_t token,int value) { (void)ctx;assert(token==1 && !value);tx_done++; }
int ndis_native_irq_connect(struct ndis_native *host,const struct ndis_native_isr *e)
{ assert(host==&n && e->fullmac && e->service && e->isr==TEST_FN(3) && e->dpc==TEST_FN(4) && e->context==0xabcd);host->isrs[0]=*e;host->isrs[0].live=true;return 1; }
int ndis_native_irq_disconnect(struct ndis_native *host,bool service,uint32_t key)
{ assert(host==&n && service && key==host->isrs[0].object);if(irq_busy) return 0;host->isrs[0].live=false;return 1; }
static int stall(void *ctx,uint32_t us) { (void)ctx;stall_us=us;return 0; }
static void dma_out(void *ctx,uint16_t port,uint8_t value) { (void)ctx;assert(port==0xd4 || port==0xd6);if(port==0xd6)assert(value==0xc1); }
static uint32_t dma_exclude(void *ctx) { (void)ctx;return 0; }
static void dma_restore(void *ctx,uint32_t flags) { (void)ctx;assert(!flags); }
static int dma_claim(void *ctx,unsigned channel,int *handle,uint32_t *generation)
{ (void)ctx;assert(channel==5);dma_claims++;*handle=2;*generation=9;return 0; }
static void dma_release(void *ctx,unsigned channel,int handle,uint32_t generation,bool quarantine)
{ (void)ctx;assert(channel==5 && handle==2 && generation==9 && !quarantine);dma_releases++; }
static uint32_t bind_alloc(void *ctx,uint32_t bytes) { (void)ctx;return ndis_nt_pool(&n.nt,0,bytes,0); }
static int bind_free(void *ctx,uint32_t at) { (void)ctx;return ndis_nt_free(&n.nt,at); }
static uint64_t bind_now(void *ctx) { (void)ctx;return ndis_execution_now(); }
static int bind_queue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ return ndis_native_enqueue(ctx,kind,fn,argc,args,ndis_execution_now(),token); }
static uint32_t unused_send(void *ctx,unsigned a,uint32_t p) { (void)ctx;(void)a;(void)p;assert(0);return 0; }
static uint32_t unused_request(void *ctx,unsigned a,bool set,uint32_t oid,uint32_t b,uint32_t bytes,uint32_t *done,uint32_t *needed)
{ (void)ctx;(void)a;(void)set;(void)oid;(void)b;(void)bytes;(void)done;(void)needed;assert(0);return 0; }
static uint32_t unused_reset(void *ctx,unsigned a) { (void)ctx;(void)a;assert(0);return 0; }
static void unused_return(void *ctx,unsigned a,uint32_t p) { (void)ctx;(void)a;(void)p;assert(0); }
static int unused_start(void *ctx,unsigned i,uint32_t c,uint32_t b,uint32_t d) { (void)ctx;(void)i;(void)c;(void)b;(void)d;assert(0);return 0; }
static int unused_halt(void *ctx,unsigned i) { (void)ctx;(void)i;assert(0);return 0; }
static void setup(void)
{
    memset(&n,0,sizeof(n));memset(&image,0,sizeof(image));memset(arena,0,sizeof(arena));memset(image_bytes,0,sizeof(image_bytes));memset(call,0,sizeof(call));
    arena_next=allocations=stores=serial=mac_handle=adapter_handle=request_fail=activate_status=0;calls=sends=transfers=tx_done=exits=faults=timers=stall_us=shutdowns=dma_claims=dma_releases=0;defer_transfer=refuse_enqueue=irq_busy=false;
    memcpy(image_bytes+0x20,"CIUKIVXD",8);pe_put32(image_bytes+0x28,0x1000);pe_put32(image_bytes+0x2c,0x1100);
    image.pe.image=image_bytes;image.pe.size=sizeof(image_bytes);image.pe.base=IMAGE_BASE;
    n.host.image=&image;n.host.generation=1;n.host.state=NDIS_HOST_LIVE;n.host.irql=0;n.host.nt=&n.nt;
    n.nt.ops.context=&n;n.nt.ops.read=guest_read;n.nt.ops.write=guest_write;n.nt.ops.store=bookkeeping;n.nt.host=&n.host;
    n.ndis.miniport=&n.miniport;n.ndis.ops.port=port;n.miniport.config=0x456;n.miniport.generation=1;
    n.services.stall=stall;
    n.sysdma.ops=(struct ndis_sysdma_ops){.out=dma_out,.exclude=dma_exclude,.restore=dma_restore,.claim=dma_claim,.release=dma_release};
    if(protocol_fixture) {
        protocol_opens=protocol_closes=protocol_sends=protocol_requests=protocol_resets=protocol_receives=protocol_receive_completes=protocol_statuses=received_context=0;
        struct ndis_bind_ops ops={.context=&n,.read=guest_read,.write=guest_write,.alloc=bind_alloc,.free=bind_free,.now=bind_now,
            .executable=executable,.enqueue=bind_queue,.result=result,.fault=fault,.send=unused_send,.request=unused_request,.reset=unused_reset,
            .returned=unused_return,.instance_start=unused_start,.instance_halt=unused_halt,.open_send=TEST_FN(1),.open_send_packets=TEST_FN(1),
            .open_transfer=TEST_FN(1),.open_reset=TEST_FN(1),.open_request=TEST_FN(1)};
        assert(ndis_bind_init(&n.binding,&ops));
    }
    assert(ndis_channel_init(&n.channel,&shared,1,0,wake,wake,tx_complete));
    assert(ndis_native_fullmac_init(&n) && n.fullmac && n.ndis.fullmac && ndis_native_fullmac_start(&n,0x555,0x666));
    for(unsigned i=0;i<32 && n.miniport.state!=NDIS_MP_RUNNING && n.miniport.state!=NDIS_MP_STOPPED;i++) ndis_native_fullmac_poll(&n);
}
static void finish(void)
{
    int halted=0;
    for(unsigned i=0;i<32 && !halted;i++) { halted=ndis_native_fullmac_halt(&n);assert(halted>=0);ndis_native_fullmac_poll(&n); }
    assert(halted==1 && exits==1 && n.miniport.state==NDIS_MP_STOPPED && !faults);
    ndis_native_fullmac_release(&n);assert(!n.fullmac && !n.ndis.fullmac && !allocations && !stores);
}
static void lifecycle_test(void)
{
    setup();assert(n.miniport.state==NDIS_MP_RUNNING && n.miniport.mtu==1500 && n.miniport.total==1514 && n.miniport.carrier);
    assert(n.miniport.address[0]==2 && n.miniport.address[5]==7 && n.miniport.context==0x12345678);
    uint8_t frame[60]={0};frame[12]=8;uint32_t token;assert(ndis_channel_send(&n.channel,frame,sizeof(frame),&token)==1);
    ndis_native_fullmac_poll(&n);ndis_native_fullmac_poll(&n);assert(sends==1 && !tx_done);
    uint32_t sent[]={n.fullmac->binding,n.fullmac->tx[0].packet,0};assert(!service(0x39,sent,3));ndis_native_fullmac_poll(&n);assert(tx_done==1);
    uint32_t header=ndis_nt_pool(&n.nt,0,60,0),out=ndis_nt_pool(&n.nt,0,4,0);assert(guest_write(0,header,frame,sizeof(frame)));
    uint32_t rx[]={out,n.fullmac->binding,0xabcd,header,14,header+14,46,46};assert(!service(0x3d,rx,8) && !g32(out));
    uint8_t received[NDIS_RING_FRAME];unsigned length;assert(ndis_channel_receive(&n.channel,received,&length)==1 && length==60 && !memcmp(frame,received,60));
    assert(!service(0x3e,&n.fullmac->binding,1));
    /* A partial lookahead reserves and executes TransferData nested within
     * the indication. Its completion restores precisely the parked frame. */
    n.host.depth=1;n.host.irql=1;rx[6]=10;assert(!service(0x3d,rx,8) && !g32(out));assert(ndis_native_fullmac_inline(&n));
    struct trap_frame tf={.eax=0,.eip=0xabcdef,.user_esp=0x7654321};assert(ndis_native_fullmac_park(&n,&tf));
    assert(n.host.irql==2 && call[calls-1].kind==NDIS_HOST_INLINE);execute(calls-1);
    tf.eip=0;assert(ndis_native_fullmac_resume(&n,&tf)==1 && tf.eip==0xabcdef && tf.user_esp==0x7654321 && n.host.irql==1);
    assert(!ndis_native_fullmac_inline(&n) && transfers==1);
    assert(ndis_channel_receive(&n.channel,received,&length)==1 && length==60 && received[14]==0x5a);
    assert(!service(0x3e,&n.fullmac->binding,1));
    defer_transfer=true;assert(!service(0x3d,rx,8));assert(ndis_native_fullmac_park(&n,&tf));execute(calls-1);
    assert(ndis_native_fullmac_resume(&n,&tf)==1 && n.fullmac->rx.live);
    uint32_t completed[]={n.fullmac->binding,n.fullmac->rx.packet,0,46};assert(!service(0x3a,completed,4));ndis_native_fullmac_poll(&n);
    assert(ndis_channel_receive(&n.channel,received,&length)==1 && length==60 && !n.fullmac->rx.live);
    assert(!service(0x3e,&n.fullmac->binding,1));
    /* No delayed use of receive context on scheduler/queue exhaustion. */
    refuse_enqueue=true;assert(!service(0x3d,rx,8) && g32(out)==NDIS_FM_RESOURCES && !n.fullmac->rx.live);
    refuse_enqueue=false;assert(!service(0x3e,&n.fullmac->binding,1));n.host.depth=0;n.host.irql=0;
    uint32_t filter=9;assert(ndis_native_fullmac_oid(&n,true,0x1010e,&filter,4));ndis_native_fullmac_poll(&n);
    assert(!n.miniport.control.live && n.miniport.control.written==4 && !n.miniport.control.status);
    assert(ndis_nt_free(&n.nt,header) && ndis_nt_free(&n.nt,out));finish();
    puts("PASS full-MAC native startup/OIDs, original packet layouts, ring TX/RX, nested sync/pending TransferData and orderly teardown");
}
static void invalid_test(void)
{
    setup();uint32_t before=shared.rx.published;unsigned old_alloc=allocations;
    assert(receive(&n,n.fullmac->binding,1,TEST_BASE,14,TEST_BASE,1501,1501)==NDIS_FM_NOT_ACCEPTED);
    assert(receive(&n,n.fullmac->binding,1,TEST_BASE,13,TEST_BASE,1,1)==NDIS_FM_NOT_ACCEPTED);
    assert(shared.rx.published==before && allocations==old_alloc && !faults);
    /* Windows permits a lookahead range at least as large as PacketSize;
     * only PacketSize bytes enter the frame, even for an enormous range. */
    assert(receive(&n,n.fullmac->binding,1,TEST_BASE,14,TEST_BASE,UINT32_MAX,46)==NDIS_FM_SUCCESS);
    uint8_t frame[NDIS_RING_FRAME];unsigned length;assert(ndis_channel_receive(&n.channel,frame,&length)==1 && length==60);
    assert(resources(&n,1,1,UINT32_MAX-3,true)==NDIS_FM_FAILURE);
    uint32_t info=ndis_nt_pool(&n.nt,0,38,0);uint8_t desc[38]={0};pe_put32(desc+22,UINT32_MAX);assert(guest_write(0,info,desc,sizeof(desc)));
    assert(resources(&n,1,1,info,true)==NDIS_FM_FAILURE);assert(ndis_nt_free(&n.nt,info));finish();
    setup(); /* A real required query failure never publishes RUNNING. */
    request_fail=0x10114;n.fullmac->phase=FMN_QUERY;n.fullmac->query=5;n.miniport.state=NDIS_MP_CONFIGURING;
    ndis_native_fullmac_poll(&n);ndis_native_fullmac_poll(&n);assert(n.miniport.state==NDIS_MP_STOPPED && n.miniport.init_failed && !faults);finish();
    puts("PASS full-MAC malformed receive/resource lengths and required-query failure containment");
}
static void platform_test(void)
{
    setup();
    uint32_t query_resources[7]={0,n.miniport.config,0,NDIS_CM_IO,0,0,0};
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS);
    n.nonpci=true;n.isa.count=1;n.isa.item[0]=(struct ndis_cm_item){.type=NDIS_CM_IO,.start=0x300,.length=16};
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS);
    query_resources[3]=NDIS_CM_IRQ;assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS);
    query_resources[1]++;assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_FAILURE);n.nonpci=false;n.isa.count=0;uint32_t t=ndis_nt_pool(&n.nt,0,12,0),out=ndis_nt_pool(&n.nt,0,32,0);uint32_t timer[3]={0,TEST_FN(11),0xabcd};
    n.nonpci=true;n.isa.count=3;
    n.isa.item[0]=(struct ndis_cm_item){.type=NDIS_CM_MEM,.flags=NDIS_CM_MEM_32BIT|NDIS_CM_MEM_PREFETCH,.start=0xd0000,.length=4096};
    n.isa.item[1]=(struct ndis_cm_item){.type=NDIS_CM_DMA,.flags=NDIS_CM_DMA_16,.start=5,.length=1};
    n.isa.item[2]=(struct ndis_cm_item){.type=NDIS_CM_IRQ,.flags=NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE,.start=11,.length=1};
    query_resources[1]=n.miniport.config;query_resources[2]=out;query_resources[3]=0;query_resources[4]=32;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS);
    uint8_t raw[32];assert(guest_read(0,out,raw,32) && pe_u16(raw+2)==20 && pe_u32(raw+4)==0xd0000 && pe_u32(raw+8)==0xd0fff && pe_u16(raw+12)==7);
    assert(raw[16]==1 && raw[17]==5 && !raw[18] && !raw[19]);
    query_resources[3]=NDIS_CM_IRQ;assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS);
    assert(guest_read(0,out,raw,16) && pe_u16(raw)==3 && pe_u16(raw+2)==11 && pe_u16(raw+6)==(1u<<11));
    /* Legacy IO_DES follows the Win98 enumerators, with separate alias
     * and decode bytes. Every record is checked before any is copied. */
    n.isa.count=1;query_resources[3]=NDIS_CM_IO;query_resources[4]=16;
    for(unsigned decode=0;decode<4;decode++) {
        n.isa.item[0]=(struct ndis_cm_item){.type=NDIS_CM_IO,.flags=decode,.start=0x300,.length=16};
        assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && guest_read(0,out,raw,16));
        static const uint8_t alias[]={0,4,16,255},mask[]={0,3,15,0};
        assert(!pe_u16(raw) && pe_u16(raw+2)==12 && pe_u16(raw+4)==0x300 && pe_u16(raw+6)==0x30f);
        assert(!pe_u16(raw+8) && raw[10]==alias[decode] && raw[11]==mask[decode] && !pe_u32(raw+12));
    }
    n.isa.item[0].start=0xffff;n.isa.item[0].length=1;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && guest_read(0,out,raw,16) && pe_u16(raw+6)==0xffff);
    n.isa.count=2;n.isa.item[1]=n.isa.item[0];n.isa.item[1].length=2;
    memset(raw,0xa5,sizeof(raw));assert(guest_write(0,out,raw,sizeof(raw)));
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_NOT_SUPPORTED && g32(out)==0xa5a5a5a5);
    n.isa.count=1;n.isa.item[0].flags=NDIS_CM_IO_MEMORY;
    /* A memory-space I/O assignment is a native memory aperture and a
     * legacy MEM_DES, never a truncated port or an invented IO_DES flag. */
    n.isa.item[0].start=0xfedc0000;n.isa.item[0].length=0x1000;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && g32(out)==0xa5a5a5a5); /* no IO match */
    query_resources[3]=NDIS_CM_MEM;
    for(unsigned decode=0;decode<4;decode++) {
        n.isa.item[0].flags=NDIS_CM_IO_MEMORY|decode;
        assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && guest_read(0,out,raw,16));
        assert(!pe_u16(raw) && pe_u16(raw+2)==20 && pe_u32(raw+4)==0xfedc0000 && pe_u32(raw+8)==0xfedc0fff);
        assert(pe_u16(raw+12)==3 && !pe_u16(raw+14));
    }
    query_resources[3]=0;query_resources[4]=16;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && g32(out+4)==0xfedc0000);
    n.isa.count=2;n.isa.item[1]=n.isa.item[0];n.isa.item[1].start=0xfffffff0;n.isa.item[1].length=17;
    memset(raw,0xa5,sizeof(raw));assert(guest_write(0,out,raw,sizeof(raw)));
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_NOT_SUPPORTED && g32(out)==0xa5a5a5a5);
    n.isa.item[1].length=1;n.isa.item[1].flags|=0x80;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_NOT_SUPPORTED && g32(out)==0xa5a5a5a5);
    n.isa.count=1;n.isa.item[0].start=UINT32_MAX;n.isa.item[0].length=1;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && g32(out+4)==UINT32_MAX && g32(out+8)==UINT32_MAX);
    n.isa.item[0].length=0;memset(raw,0xa5,sizeof(raw));assert(guest_write(0,out,raw,sizeof(raw)));
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_NOT_SUPPORTED && g32(out)==0xa5a5a5a5);
    /* Memory queries merge native MemConfig and memory-space IOConfig in
     * assignment order. A short capacity copies only complete records. */
    n.isa.count=3;
    n.isa.item[0]=(struct ndis_cm_item){.type=NDIS_CM_IO,.start=0x300,.length=16};
    n.isa.item[1]=(struct ndis_cm_item){.type=NDIS_CM_IO,.flags=NDIS_CM_IO_MEMORY,.start=0x10000000,.length=4096};
    n.isa.item[2]=(struct ndis_cm_item){.type=NDIS_CM_MEM,.flags=NDIS_CM_MEM_32BIT,.start=0xf0000000,.length=4096};
    query_resources[3]=NDIS_CM_MEM;query_resources[4]=31;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && g32(out+4)==0x10000000 && g32(out+16)==0xa5a5a5a5);
    query_resources[4]=32;
    assert(platform_service(&n,0x56,query_resources,7)==NDIS_FM_SUCCESS && g32(out+20)==0xf0000000);
    n.nonpci=false;n.isa.count=0;
    assert(guest_write(0,t,timer,12));uint32_t set[2]={t,0};assert(!platform_service(&n,0x0c,set,2));
    ndis_native_fullmac_poll(&n);ndis_native_fullmac_poll(&n);assert(timers==1 && !g32(t));
    set[1]=100;assert(!platform_service(&n,0x0c,set,2));uint32_t cancel[2]={t,out};assert(!platform_service(&n,0x0d,cancel,2) && !g32(t) && (g32(out)&255)==1);
    uint32_t delay=17;assert(!platform_service(&n,0x0e,&delay,1) && stall_us==17);
    uint32_t interrupt=ndis_nt_pool(&n.nt,0,20,0),args[10]={out,interrupt,adapter_handle,TEST_FN(3),0xabcd,TEST_FN(4),11,11,1,0};
    assert(!platform_service(&n,0x0f,args,10) && !g32(out) && g32(interrupt+4)==0xabcd && g32(interrupt+8)==TEST_FN(3));
    n.host.depth=1;n.host.irql=0;n.host.dirql=16;uint32_t sync[3]={interrupt,TEST_FN(12),0xabcd};
    assert(platform_service(&n,0x11,sync,3)==NDIS_FM_PENDING && n.host.synchronized && n.host.irql==16);
    struct trap_frame tf={.eax=NDIS_FM_PENDING,.eip=0x1234};assert(ndis_native_fullmac_park(&n,&tf));execute(calls-1);
    assert(ndis_native_fullmac_resume(&n,&tf)==1 && tf.eax==1 && tf.eip==0x1234 && !n.host.synchronized && !n.host.irql);
    irq_busy=true;assert(platform_service(&n,0x10,&interrupt,1)==NDIS_FM_PENDING);assert(ndis_native_fullmac_park(&n,&tf));
    assert(ndis_native_fullmac_resume(&n,&tf)==-1 && n.isrs[0].live);irq_busy=false;
    assert(ndis_native_fullmac_resume(&n,&tf)==1 && !n.isrs[0].live && !g32(interrupt+16));n.host.depth=0;
    uint32_t information=ndis_nt_pool(&n.nt,0,38,0);uint8_t ai[38]={0};pe_put32(ai,5);ai[4]=1;pe_put32(ai+10,1);pe_put32(ai+6,TEST_FN(13));n.nonpci=true;
    assert(guest_write(0,information,ai,sizeof(ai)));uint32_t reg[6]={out,mac_handle,0x76543210,0x987,n.fullmac->name,information};
    for(unsigned failure=0;failure<2;failure++) {
        activate_status=failure?NDIS_FM_FAILURE:0;n.host.depth=1;
        assert(service(0x35,reg,6)==NDIS_FM_PENDING && !g32(out));
        assert(ndis_native_fullmac_park(&n,&tf));unsigned before=dma_claims;execute(calls-1);assert(dma_claims==before);
        assert(ndis_native_fullmac_resume(&n,&tf)==1 && tf.eax==activate_status);
        if(!failure) { uint32_t extra=g32(out);assert(extra && extra!=adapter_handle && dma_claims==before+1 && n.isa_bus_master_used);
            assert(!service(0x36,&extra,1) && dma_releases==1); }
        else assert(!g32(out) && !ndis_fullmac_adapter(n.ndis.fullmac,1));
    }
    n.host.depth=0;n.nonpci=false;assert(dma_claims==1 && dma_releases==1 && ndis_nt_free(&n.nt,information));
    assert(ndis_nt_free(&n.nt,t) && ndis_nt_free(&n.nt,out) && ndis_nt_free(&n.nt,interrupt));finish();
    puts("PASS full-MAC VxD timer/stall/interrupt layouts, synchronization, pending IRQ removal and real adapter activation");
}
static void protocol_test(bool vxd)
{
    protocol_fixture=true;setup();assert(n.fullmac->published && n.binding.adapter[0].running);
    uint32_t memory=ndis_nt_pool(&n.nt,0,512,0),chars=memory+64;
    struct ndis_proto_chars32 p={.major=3,.open_complete=TEST_FN(30),.close_complete=TEST_FN(31),.send_complete=TEST_FN(32),
        .request_complete=TEST_FN(33),.reset_complete=TEST_FN(34),.receive=TEST_FN(35),.receive_complete=TEST_FN(36),
        .status=TEST_FN(37),.status_complete=TEST_FN(38),.name_length=2,.name_maximum=2,.name_buffer=memory+192};
    if(vxd) {
        uint8_t raw[66]={3,10};memcpy(raw+6,&p.open_complete,40);pe_put32(raw+62,memory+192);
        assert(guest_write(0,chars,raw,66) && guest_write(0,memory+192,"P",2));
        assert(!ndis_bind_vxd_register_protocol(&n.binding,memory,memory+4,chars,66));
    } else {
        uint16_t name='P';assert(guest_write(0,chars,&p,56) && guest_write(0,memory+192,&name,2));
        assert(!ndis_bind_register_protocol(&n.binding,memory,memory+4,chars,56));
    }
    assert(!g32(memory));uint32_t protocol=g32(memory+4);
    uint32_t adapter_name=n.binding.adapter[0].name_string;
    if(vxd) {
        adapter_name=memory+208;w32(adapter_name+4,adapter_name+8);
        assert(guest_write(0,adapter_name+8,"\\Device\\MODEL",14));
    }
    w32(memory+8,0);
    uint32_t open[11]={memory,memory+12,memory+16,memory+20,memory+8,1,protocol,111,adapter_name,0,0};
    assert(!ndis_bind_open_adapter(&n.binding,open) && g32(memory)==NDIS_FM_PENDING);uint32_t first=g32(memory+16);
    open[7]=222;open[2]=memory+24;assert(!ndis_bind_open_adapter(&n.binding,open) && g32(memory)==NDIS_FM_PENDING);uint32_t second=g32(memory+24);
    for(unsigned i=0;i<4;i++) { ndis_native_fullmac_poll(&n);assert(ndis_bind_poll(&n.binding)>=-EAGAIN); }
    assert(protocol_opens==2 && first!=second && n.fullmac->opens && n.fullmac->opens->next && n.fullmac->opens->lower!=n.fullmac->opens->next->lower);
    struct fmn_open *a=foreign_binding(n.fullmac,first,false),*b=foreign_binding(n.fullmac,second,false);assert(a && b);
    assert(ndis_bind_vxd_open(&n.binding,first)==vxd);
    if(vxd) {
        assert(g32(first)==0x4e504f4e && g32(first+16)==first && g32(first+0x3c)==TEST_FN(1));
        assert(g32(first+0x44)==TEST_FN(32) && g32(first+0x4c)==TEST_FN(35) && g32(first+0x74)==TEST_FN(33));
    }
    uint32_t packet=ndis_nt_pool(&n.nt,0,192,0),mdl=ndis_nt_pool(&n.nt,0,28,0),data=ndis_nt_pool(&n.nt,0,60,0);
    uint32_t packet_prefix[8]={0,60,mdl,mdl},buffer[7]={0,28,0,data,data,60,0};uint8_t frame[60]={0};frame[12]=8;
    if(vxd) { buffer[1]=data;buffer[2]=0;buffer[3]=60; }
    assert(guest_write(0,packet,packet_prefix,32) && guest_write(0,mdl,buffer,vxd?16:28) && guest_write(0,data,frame,60));
    assert(ndis_bind_send(&n.binding,first,packet)==NDIS_FM_PENDING);ndis_native_fullmac_poll(&n);
    struct fmn_packet *sent=n.fullmac->packets;assert(sent && sent->open==a && sent->original==packet && g32(sent->descriptor+4)==sent->data);
    assert(!ndis_bind_close_adapter(&n.binding,memory,first) && g32(memory)==NDIS_FM_PENDING && !a->request);
    uint32_t send_complete[]={a->lower,sent->packet,0};assert(!service(0x39,send_complete,3));
    for(unsigned i=0;i<6;i++) { ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding); }
    assert(protocol_sends==1 && protocol_closes==1 && !foreign_binding(n.fullmac,first,false));
    struct ndis_request32 request={.oid=0x10114,.buffer=memory+48,.length=4};assert(guest_write(0,chars,&request,vxd?40:sizeof(request)));
    short_request=vxd?chars:0;
    assert(ndis_bind_request_service(&n.binding,memory,second,chars)==NDIS_FM_PENDING);
    for(unsigned i=0;i<3;i++) { ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding); }
    assert(protocol_requests==1 && g32(chars+32)==4);short_request=0;
    assert(ndis_bind_reset_service(&n.binding,memory,second)==NDIS_FM_PENDING);
    for(unsigned i=0;i<3;i++) { ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding); }
    assert(protocol_resets==1);
    transfer_binding=second;transfer_packet=packet;transfer_count=memory+44;
    uint32_t rx[]={memory,b->lower,0xabcd,data,14,data+14,46,46};assert(!service(0x3d,rx,8) && !g32(memory));
    assert(!service(0x3e,&b->lower,1));(void)ndis_bind_poll(&n.binding);
    assert(protocol_receives==1 && received_context==222 && protocol_receive_completes==1 && g32(transfer_count)==32);
    transfer_packet=transfer_binding=transfer_count=0;
    uint32_t indication[]={b->lower,0x4001000b,0,0};assert(!service(0x3f,indication,4) && !service(0x40,&b->lower,1));(void)ndis_bind_poll(&n.binding);assert(protocol_statuses==2);
    /* NDIS3 has no PnP Unbind callback: orderly adapter removal still
     * closes the genuine lower binding before freeing its upper block. */
    for(unsigned i=0;i<16 && n.miniport.state!=NDIS_MP_STOPPED;i++) { assert(ndis_native_fullmac_halt(&n)>=0);(void)ndis_bind_poll(&n.binding);ndis_native_fullmac_poll(&n); }
    assert(!n.fullmac->opens && n.miniport.state==NDIS_MP_STOPPED);
    assert(!ndis_bind_deregister_protocol(&n.binding,memory,protocol) && !g32(memory));
    assert(ndis_nt_free(&n.nt,packet) && ndis_nt_free(&n.nt,mdl) && ndis_nt_free(&n.nt,data) && ndis_nt_free(&n.nt,memory));
    ndis_native_fullmac_release(&n);assert(!allocations && !stores && !faults);protocol_fixture=false;
    puts(vxd?"PASS full-MAC Win9x protocol table/open/buffer ABI, send/request/reset/receive/transfer/close":"PASS full-MAC distinct protocol bindings, asynchronous open/close/send/request/reset, targeted receive/status and NDIS3 removal");
}
static int admission_begin(void *ctx) { (void)ctx;admission_begins++;return 1; }
static int admission_clear(void *ctx) { (void)ctx;admission_clears++;return 1; }
static void admission_stop(void *ctx,const char *why) { (void)ctx;fault(&n,why); }
static void raw_medium_test(void)
{
    /* A Token Ring, FDDI or other MAC selects its own medium, OIDs and
     * frame sizes. An Ethernet bootstrap must not prevent protocols from
     * opening it. Registration alone does not pass packet admission. */
    const uint32_t media[]={1,2,4,10};
    for(unsigned m=0;m<sizeof(media)/sizeof(media[0]);m++) {
        medium_fixture=media[m];protocol_fixture=true;setup();
        assert(n.miniport.state==NDIS_MP_RUNNING && n.miniport.medium==medium_fixture && n.miniport.total==8192 && n.miniport.mtu==8170);
        assert(n.binding.adapter[0].running && n.binding.adapter[0].medium==medium_fixture && !n.miniport.filter && !shared.tx.published && !n.netif);
        struct ndis_activation admission={.state=NDIS_ACT_TESTING,.ops={.begin=admission_begin,.clear=admission_clear,.stop=admission_stop}};
        n.packet_admission=&admission;admission_begins=admission_clears=0;
        uint32_t memory=ndis_nt_pool(&n.nt,0,512,0),chars=memory+64;
        struct ndis_proto_chars32 p={.major=3,.open_complete=TEST_FN(30),.close_complete=TEST_FN(31),.send_complete=TEST_FN(32),
            .receive=TEST_FN(35),.receive_complete=TEST_FN(36),.name_length=2,.name_maximum=2,.name_buffer=memory+192};
        uint16_t name='R';assert(guest_write(0,chars,&p,56) && guest_write(0,memory+192,&name,2));
        assert(!ndis_bind_register_protocol(&n.binding,memory,memory+4,chars,56) && !g32(memory));uint32_t protocol=g32(memory+4);
        w32(memory+8,medium_fixture);
        uint32_t open[11]={memory,memory+12,memory+16,memory+20,memory+8,1,protocol,333,n.binding.adapter[0].name_string,0,0};
        assert(!ndis_bind_open_adapter(&n.binding,open) && g32(memory)==NDIS_FM_PENDING);uint32_t binding=g32(memory+16);
        for(unsigned i=0;i<4;i++) { ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding); }
        struct fmn_open *o=foreign_binding(n.fullmac,binding,false);assert(o && protocol_opens==1 && !admission_begins);
        uint32_t packet=ndis_nt_pool(&n.nt,0,192,0),mdl=ndis_nt_pool(&n.nt,0,28,0),data=ndis_nt_pool(&n.nt,0,8192,0);
        uint32_t prefix[8]={0,4128,mdl,mdl},buffer[7]={0,28,0,data,data,4128,0};
        uint8_t bytes[256];memset(bytes,0x6d,sizeof(bytes));
        for(unsigned offset=0;offset<8192;offset+=sizeof(bytes)) assert(guest_write(0,data+offset,bytes,sizeof(bytes)));
        assert(guest_write(0,packet,prefix,sizeof(prefix)) && guest_write(0,mdl,buffer,sizeof(buffer)));
        expected_header=32;expected_payload=4096;
        transfer_binding=binding;transfer_packet=packet;transfer_count=memory+28;
        uint32_t rx[]={memory,o->lower,0xabcd,data,32,data+32,4096,4096};
        assert(!service(0x3d,rx,8) && !g32(memory));(void)ndis_bind_poll(&n.binding);
        assert(protocol_receives==1 && n.fullmac->peer_seen && !admission_begins && !admission.tested);
        assert(g32(data)==0x6d6d6d6d && !shared.rx.published);
        assert(!service(0x3e,&o->lower,1));(void)ndis_bind_poll(&n.binding);
        /* A partial MAC lookahead writes TransferData after this exact
         * header; ProtocolReceive's own TransferData uses the retained copy. */
        rx[6]=1;n.host.depth=1;n.host.irql=1;defer_transfer=true;
        assert(!service(0x3d,rx,8) && !g32(memory));struct trap_frame tf={.eip=0xabcdef};
        assert(ndis_native_fullmac_park(&n,&tf));execute(calls-1);assert(ndis_native_fullmac_resume(&n,&tf)==1);
        struct fmn_packet *r=n.fullmac->packets;assert(r && r->receive && r->header==32 && g32(r->descriptor+4)==r->data+32);
        uint32_t completed[]={o->lower,r->packet,0,4096};assert(!service(0x3a,completed,4));
        ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding);
        assert(protocol_receives==2 && !n.fullmac->packets && g32(data)==0x5a5a5a5a);
        assert(!service(0x3e,&o->lower,1));(void)ndis_bind_poll(&n.binding);n.host.depth=0;n.host.irql=0;
        transfer_packet=0;defer_transfer=false;
        /* A final real TX, following a copied real RX, closes admission.
         * A pending send or bootstrap success alone cannot close it. */
        assert(ndis_bind_send(&n.binding,binding,packet)==NDIS_FM_PENDING && admission_begins==1 && admission.rx && !admission.tx);
        ndis_native_fullmac_poll(&n);r=n.fullmac->packets;assert(r && r->probe && !r->receive && !admission.tx);
        uint32_t sent[]={o->lower,r->packet,0};assert(!service(0x39,sent,3));
        ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding);ndis_activation_poll(&admission,ndis_execution_now());
        assert(admission.state==NDIS_ACT_READY && admission.tested && admission_clears==1 && !admission.attempt && !shared.rx.published);
        /* Driver-reported limit and integer overflow, not an Ethernet cap. */
        buffer[5]=8193;assert(guest_write(0,mdl,buffer,sizeof(buffer)));
        unsigned before=allocations;assert(ndis_bind_send(&n.binding,binding,packet)==NDIS_FM_FAILURE && allocations==before);
        assert(receive(&n,o->lower,1,data,8193,data,0,0)==NDIS_FM_NOT_ACCEPTED);
        assert(receive(&n,o->lower,1,data,32,data,UINT32_MAX,UINT32_MAX)==NDIS_FM_NOT_ACCEPTED);
        /* Administrative Disable drains and closes the foreign MAC open;
         * Enable republishes the real medium without an Ethernet filter. */
        int paused=0;
        for(unsigned i=0;i<16 && !paused;i++) {
            paused=ndis_native_fullmac_admin(&n,false);assert(paused>=0);
            ndis_native_fullmac_poll(&n);(void)ndis_bind_poll(&n.binding);
        }
        /* NDIS3 has no PnP Unbind callback and did not request Close here:
         * removal closes the lower open without fabricating CloseComplete. */
        assert(paused==1 && !n.fullmac->published && !n.fullmac->opens && !protocol_closes);
        assert(ndis_native_fullmac_admin(&n,true)==1 && n.fullmac->published && n.binding.adapter[0].running && !n.miniport.filter);
        for(unsigned i=0;i<16 && n.miniport.state!=NDIS_MP_STOPPED;i++) { assert(ndis_native_fullmac_halt(&n)>=0);(void)ndis_bind_poll(&n.binding);ndis_native_fullmac_poll(&n); }
        assert(n.miniport.state==NDIS_MP_STOPPED && !n.fullmac->opens);
        assert(!ndis_bind_deregister_protocol(&n.binding,memory,protocol) && !g32(memory));
        assert(ndis_nt_free(&n.nt,packet) && ndis_nt_free(&n.nt,mdl) && ndis_nt_free(&n.nt,data) && ndis_nt_free(&n.nt,memory));
        ndis_native_fullmac_release(&n);assert(!allocations && !stores && !faults);
    }
    medium_fixture=0;protocol_fixture=false;expected_header=14;expected_payload=46;
    puts("PASS full-MAC Token Ring/FDDI/other media, exact headers, frames above Ethernet limits, nested transfers, actual protocol packet admission and Disable/Enable");
}
static void shutdown_test(void)
{
    setup();uint32_t args[3]={adapter_handle,0xbeef,TEST_FN(16)};
    assert(!platform_service(&n,0x43,args,3));
    assert(!platform_service(&n,0x47,args,1));
    assert(!platform_service(&n,0x43,args,3));
    assert(!ndis_native_fullmac_shutdown(&n));
    assert(ndis_native_fullmac_shutdown(&n)==1 && shutdowns==1 && !exits && !n.miniport.halted);
    assert(ndis_native_fullmac_shutdown(&n)==1 && ndis_native_fullmac_halt(&n)==1 && shutdowns==1 && !exits);
    /* The fixture represents the caller's subsequent fence. The shutdown
     * result itself neither closes the MAC nor releases its memory. */
    ndis_native_fullmac_release(&n);assert(!allocations && !stores && !faults);
    puts("PASS full-MAC actual system shutdown registration/deregistration, callback once and no Remove/Unload");
}
int main(void) { lifecycle_test();invalid_test();platform_test();protocol_test(false);protocol_test(true);raw_medium_test();shutdown_test();return 0; }
