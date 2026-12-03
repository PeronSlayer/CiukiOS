/* fx-ndis round 29: the NDIS protocol / intermediate-driver binding engine
 * (src/kernel/ndis/binding.c) against a model of an ANS-style driver: one
 * image that is both a protocol (bound below to the host's adapter) and a
 * layered miniport (its virtual adapters above). Synthetic; no vendor code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/binding.h"
#include <ciuki/abi.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BASE 0x100000u
#define SIZE 0x200000u
#define CODE 0x400000u
static uint8_t mem[SIZE];
static uint32_t brk_at=BASE+0x1000;
static int allocations;
static uint64_t clock_us;
static struct ndis_binding e;
static char faulted[64];
enum { F_BIND=1,F_UNBIND,F_PNP,F_OPEN_COMPLETE,F_CLOSE_COMPLETE,F_SEND_COMPLETE,F_TRANSFER_COMPLETE,F_RESET_COMPLETE,
       F_REQUEST_COMPLETE,F_RECEIVE,F_RECEIVE_COMPLETE,F_STATUS,F_STATUS_COMPLETE,F_RECEIVE_PACKET,F_UNLOAD,
       F_MP_INIT=40,F_MP_HALT,F_MP_QUERY,F_MP_SET,F_MP_RESET,F_MP_SEND,F_MP_SEND_PACKETS,F_MP_RETURN,
       F_V_SEND=60,F_V_SEND_PACKETS,F_V_TRANSFER,F_V_RESET,F_V_REQUEST,F_BOGUS=0x900 };
#define FN(k) (CODE+(k)*16u)
/* ---- host memory ---- */
static bool in_range(uint32_t at,uint32_t bytes) { return at>=BASE && bytes<=SIZE && at-BASE<=SIZE-bytes; }
static int m_read(void *c,uint32_t at,void *out,uint32_t n) { (void)c;if(!in_range(at,n)) return 0;memcpy(out,mem+(at-BASE),n);return 1; }
static int m_write(void *c,uint32_t at,const void *in,uint32_t n) { (void)c;if(!in_range(at,n)) return 0;memcpy(mem+(at-BASE),in,n);return 1; }
static bool pool_dry,vxd_fixture,buffer_busy;
static uint32_t m_alloc(void *c,uint32_t n)
{
    (void)c;if(pool_dry) return 0;
    uint32_t at=(brk_at+15)&~15u;if(at+n+16>BASE+SIZE) return 0;
    memset(mem+(at-BASE),0,n);brk_at=at+n;allocations++;return at;
}
static int m_free(void *c,uint32_t at) { (void)c;assert(in_range(at,1));allocations--;return 1; }
static uint64_t m_now(void *c) { (void)c;return clock_us; }
static bool m_exec(void *c,uint32_t fn) { (void)c;return fn>=CODE && fn<CODE+0x1000; }
static uint32_t rd32(uint32_t at) { uint32_t v;assert(m_read(0,at,&v,4));return v; }
static void wr32(uint32_t at,uint32_t v) { assert(m_write(0,at,&v,4)); }
static uint32_t scratch(uint32_t n) { return m_alloc(0,n); }
/* ---- queued driver calls ---- */
static struct { uint32_t token,fn,args[7];unsigned argc;bool done,live;uint32_t value; } q[256];
static uint32_t next_token=1;
static unsigned queued,hang_fn;
static int m_enqueue(void *c,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *a,uint32_t *token)
{
    (void)c;(void)kind;assert(argc<=7);
    for(unsigned i=0;i<256;i++) if(!q[i].live) {
        q[i].live=true;q[i].done=false;q[i].fn=fn;q[i].argc=argc;memcpy(q[i].args,a,argc*4);
        q[i].token=*token=next_token++;queued++;return 1;
    }
    return 0;
}
static int m_result(void *c,uint32_t token,uint32_t *value)
{
    (void)c;
    for(unsigned i=0;i<256;i++) if(q[i].live && q[i].done && q[i].token==token) { *value=q[i].value;q[i].live=false;return 1; }
    return 0;
}
static void m_fault(void *c,const char *why) { (void)c;snprintf(faulted,sizeof(faulted),"%s",why); }
static unsigned records;
static void m_record(void *c,const char *w) { (void)c;assert(w);records++; }
/* ---- the lower adapter model ---- */
static uint32_t send_answer=NDIS_BIND_PENDING,request_answer=NDIS_BIND_PENDING,reset_answer=NDIS_BIND_PENDING;
static unsigned lower_sends,lower_requests,lower_resets,returned_count;
static uint32_t last_send,last_oid,last_buffer,last_bytes,returned_last;
static bool last_set;
static uint32_t l_send(void *c,unsigned a,uint32_t p) { (void)c;assert(a<NDIS_BIND_ADAPTERS);lower_sends++;last_send=p;return send_answer; }
static uint32_t l_request(void *c,unsigned a,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes,uint32_t *done,uint32_t *needed)
{ (void)c;(void)a;lower_requests++;last_set=set;last_oid=oid;last_buffer=buffer;last_bytes=bytes;*done=4;*needed=0;return request_answer; }
static uint32_t l_reset(void *c,unsigned a) { (void)c;(void)a;lower_resets++;return reset_answer; }
static void l_returned(void *c,unsigned a,uint32_t p) { (void)c;(void)a;returned_count++;returned_last=p; }
static unsigned starts,halts;
static uint32_t start_chars,start_bytes,start_context;
static bool start_refuse;
static int l_start(void *c,unsigned i,uint32_t chars,uint32_t bytes,uint32_t context)
{ (void)c;(void)i;if(start_refuse) return 0;starts++;start_chars=chars;start_bytes=bytes;start_context=context;return 1; }
static int l_halt(void *c,unsigned i) { (void)c;(void)i;halts++;return 1; }
static const struct ndis_bind_ops ops={0,m_read,m_write,m_alloc,m_free,m_now,m_exec,m_enqueue,m_result,m_fault,m_record,
    l_send,l_request,l_reset,l_returned,l_start,l_halt,FN(F_V_SEND),FN(F_V_SEND_PACKETS),FN(F_V_TRANSFER),FN(F_V_RESET),FN(F_V_REQUEST)};
/* ---- the model driver ---- */
static uint32_t protocol_handle,second_handle,im_handle,open_handle,virtual_name,medium_array,device_context_area;
static uint32_t bind_mode;          /* 0 success, 1 pend, 2 fail, 3 complete inside then pend, 4 hang, 5 complete inside, return success */
static uint32_t unbind_mode;        /* 0 close + success, 1 leave open, 2 pend close, 3 pend unbind */
static uint32_t pending_bind_context,pending_unbind_context;
static unsigned binds,unbinds,pnp_events[8],close_completes,send_completes,request_completes,receives,receive_completes;
static unsigned pnp_mode;
static uint32_t pending_pnp;
static unsigned statuses,status_completes,receive_packets,reset_completes;
static uint32_t last_complete_status,last_complete_packet,last_status_code,last_status_bytes,got_packet,receive_hold=1;
static uint8_t last_status_data[8];
static uint32_t wide(const char *s)
{
    unsigned n=(unsigned)strlen(s);uint32_t at=scratch(8+2*n+2);
    uint16_t l=(uint16_t)(2*n),m=(uint16_t)(2*n+2);uint32_t b=at+8;
    assert(m_write(0,at,&l,2) && m_write(0,at+2,&m,2) && m_write(0,at+4,&b,4));
    for(unsigned i=0;i<n;i++) { uint16_t ch=(uint8_t)s[i];assert(m_write(0,b+2*i,&ch,2)); }
    return at;
}
static void ascii_of(uint32_t string,char *out)
{
    uint16_t l;uint32_t b;assert(m_read(0,string,&l,2) && m_read(0,string+4,&b,4));
    if(vxd_fixture) { assert(l<200 && m_read(0,b,out,l));out[l]=0;return; }
    for(unsigned i=0;i<l/2u;i++) { uint16_t ch;assert(m_read(0,b+2*i,&ch,2));out[i]=(char)ch; }
    out[l/2]=0;
}
static char bound_device[96],bound_path[200];
static uint32_t open_adapter(uint32_t protocol,uint32_t name,uint32_t *binding,uint32_t *selected)
{
    uint32_t out=scratch(16);
    uint32_t a[11]={out,out+4,out+8,out+12,medium_array,2,protocol,0xc0de,name,0,0};
    assert(ndis_bind_open_adapter(&e,a)==0);
    *binding=rd32(out+8);*selected=rd32(out+12);return rd32(out);
}
static void execute(unsigned i)
{
    uint32_t *a=q[i].args,value=0;unsigned k=(q[i].fn-CODE)/16;
    switch(k) {
    case F_BIND: {
        binds++;ascii_of(a[2],bound_device);ascii_of(a[3],bound_path);
        if(bind_mode==2) { wr32(a[0],NDIS_BIND_FAILURE);break; }
        uint32_t binding,selected;
        uint32_t status=open_adapter(protocol_handle,a[2],&binding,&selected);
        assert(status==NDIS_BIND_SUCCESS && selected==1);open_handle=binding;
        if(im_handle) assert(ndis_bind_im_initialize(&e,im_handle,virtual_name,device_context_area)==NDIS_BIND_SUCCESS);
        if(bind_mode==1) { pending_bind_context=a[1];wr32(a[0],NDIS_BIND_PENDING);break; }
        if(bind_mode==3) { assert(ndis_bind_complete_bind(&e,a[1],NDIS_BIND_SUCCESS,0)==0);wr32(a[0],NDIS_BIND_PENDING);break; }
        if(bind_mode==5) { assert(ndis_bind_complete_bind(&e,a[1],NDIS_BIND_SUCCESS,0)==0);wr32(a[0],NDIS_BIND_SUCCESS);break; }
        wr32(a[0],NDIS_BIND_SUCCESS);break;
    }
    case F_UNBIND: {
        unbinds++;assert(a[1]==0xc0de);
        if(im_handle) {
            uint32_t block=0;
            for(unsigned v=0;v<NDIS_BIND_INSTANCES;v++) if(e.instance[v].state==NDIS_IM_RUNNING) block=e.adapter[e.instance[v].adapter].block;
            if(block) assert(ndis_bind_im_deinitialize(&e,block)==NDIS_BIND_SUCCESS);
            else (void)ndis_bind_im_cancel(&e,im_handle,virtual_name);
        }
        if(unbind_mode==1) { wr32(a[0],NDIS_BIND_SUCCESS);break; }
        uint32_t st=scratch(4);assert(ndis_bind_close_adapter(&e,st,open_handle)==0);
        if(unbind_mode==2) assert(rd32(st)==NDIS_BIND_PENDING);else assert(rd32(st)==NDIS_BIND_SUCCESS);
        if(unbind_mode==3) { pending_unbind_context=a[2];wr32(a[0],NDIS_BIND_PENDING);break; }
        wr32(a[0],NDIS_BIND_SUCCESS);break;
    }
    case F_PNP: {
        uint32_t code=rd32(a[1]);assert(code<8);pnp_events[code]++;value=NDIS_BIND_SUCCESS;
        if(code==NDIS_NET_EVENT_QUERY_REMOVE) {
            assert(a[0]==0xc0de && !unbinds);
            if(pnp_mode==1) value=NDIS_BIND_FAILURE;
            if(pnp_mode==2 || pnp_mode==3) {
                pending_pnp=a[1];value=NDIS_BIND_PENDING;
                if(pnp_mode==3) ndis_bind_complete_pnp(&e,NDIS_BIND_SUCCESS,open_handle,pending_pnp);
            }
        }
        break;
    }
    case F_CLOSE_COMPLETE:close_completes++;assert(a[1]==NDIS_BIND_SUCCESS);break;
    case F_SEND_COMPLETE:send_completes++;last_complete_packet=a[1];last_complete_status=a[2];break;
    case F_REQUEST_COMPLETE:request_completes++;last_complete_packet=a[1];last_complete_status=a[2];break;
    case F_RESET_COMPLETE:reset_completes++;last_complete_status=a[1];break;
    case F_RECEIVE_PACKET:receive_packets++;got_packet=a[1];value=receive_hold;break;
    case F_RECEIVE: {
        receives++;assert(a[3]==14);
        uint8_t h[14];assert(m_read(0,a[2],h,14) && h[12]==0x08 && h[13]==0x00);
        got_packet=ndis_bind_get_received_packet(&e,open_handle,a[1]);
        if(vxd_fixture && got_packet) assert(rd32(rd32(got_packet+8)+12)==60);
        value=NDIS_BIND_SUCCESS;break;
    }
    case F_RECEIVE_COMPLETE:receive_completes++;break;
    case F_STATUS:statuses++;last_status_code=a[1];last_status_bytes=a[3];if(a[3]) assert(m_read(0,a[2],last_status_data,a[3]<8?a[3]:8));break;
    case F_STATUS_COMPLETE:status_completes++;break;
    default:assert(!"unexpected driver call");
    }
    q[i].value=value;q[i].done=true;
}
static unsigned run(void)
{
    unsigned n=0;
    for(unsigned pass=0;pass<64;pass++) {
        bool any=false;
        for(unsigned i=0;i<256;i++) if(q[i].live && !q[i].done) {
            if(hang_fn && q[i].fn==FN(hang_fn)) continue;
            execute(i);any=true;n++;
        }
        int r=ndis_bind_poll(&e);
        if(!any && r!=-EAGAIN) break;
        if(!any) break;
    }
    return n;
}
static void settle(void) { for(int i=0;i<8;i++) { run();(void)ndis_bind_poll(&e); } }
/* NDIS_PROTOCOL_CHARACTERISTICS 5.0 of the model. */
static uint32_t make_chars(unsigned major,const char *name,bool packets,bool with_unbind)
{
    struct ndis_proto_chars32 c={0};c.major=(uint8_t)major;
    c.open_complete=FN(F_OPEN_COMPLETE);c.close_complete=FN(F_CLOSE_COMPLETE);c.send_complete=FN(F_SEND_COMPLETE);
    c.transfer_complete=FN(F_TRANSFER_COMPLETE);c.reset_complete=FN(F_RESET_COMPLETE);c.request_complete=FN(F_REQUEST_COMPLETE);
    c.receive=FN(F_RECEIVE);c.receive_complete=FN(F_RECEIVE_COMPLETE);c.status=FN(F_STATUS);c.status_complete=FN(F_STATUS_COMPLETE);
    uint32_t n=wide(name);uint16_t l,m;uint32_t b;assert(m_read(0,n,&l,2) && m_read(0,n+2,&m,2) && m_read(0,n+4,&b,4));
    c.name_length=l;c.name_maximum=m;c.name_buffer=b;
    if(major>=4) { c.receive_packet=packets?FN(F_RECEIVE_PACKET):0;c.bind=FN(F_BIND);c.unbind=with_unbind?FN(F_UNBIND):0;c.pnp=FN(F_PNP);c.unload=FN(F_UNLOAD); }
    uint32_t at=scratch(sizeof(c));assert(m_write(0,at,&c,sizeof(c)));return at;
}
static uint32_t make_mp_chars(unsigned major,unsigned minor)
{
    uint32_t c[31]={0};uint8_t *p=(uint8_t *)c;p[0]=(uint8_t)major;p[1]=(uint8_t)minor;
    c[5]=FN(F_MP_HALT);c[7]=FN(F_MP_INIT);c[9]=FN(F_MP_QUERY);c[11]=FN(F_MP_RESET);c[13]=FN(F_MP_SET);
    c[16]=FN(F_MP_SEND_PACKETS);c[15]=FN(F_MP_RETURN);
    uint32_t at=scratch(124);assert(m_write(0,at,c,124));return at;
}
static uint32_t reg(uint32_t chars,uint32_t bytes,uint32_t *handle)
{
    uint32_t out=scratch(8);assert(ndis_bind_register_protocol(&e,out,out+4,chars,bytes)==0);
    *handle=rd32(out+4);return rd32(out);
}
/* A packet: descriptor (OOB at 56) with one buffer of the given frame. */
static uint32_t make_packet(const uint8_t *frame,unsigned bytes,uint32_t status)
{
    uint32_t p=scratch(200),mdl=scratch(28),data=scratch(bytes?bytes:1);
    if(bytes) assert(m_write(0,data,frame,bytes));
    uint32_t d[7]={0,bytes,mdl,mdl,0,1,0};assert(m_write(0,p,d,28));
    uint16_t oob=56;assert(m_write(0,p+30,&oob,2));wr32(p+56+28,status);
    uint32_t b[7]={0,(28u<<16)|0,0,data,data,bytes,0};b[1]=28;assert(m_write(0,mdl,b,28));
    return p;
}
static uint32_t m_buffer(void *ctx,uint32_t buffer,uint32_t bytes)
{
    uint32_t at=m_alloc(ctx,28);if(!at) return 0;
    uint32_t b[7]={0,28u|(4u<<16),0,buffer,buffer&~4095u,bytes,buffer&4095u};
    assert(m_write(0,at,b,sizeof(b)));return at;
}
static int m_buffer_free(void *ctx,uint32_t mdl) { return buffer_busy?0:m_free(ctx,mdl); }
static void fresh(void)
{
    vxd_fixture=buffer_busy=false;
    memset(q,0,sizeof(q));memset(mem,0,sizeof(mem));brk_at=BASE+0x1000;allocations=0;faulted[0]=0;clock_us=1000;
    protocol_handle=second_handle=im_handle=open_handle=0;bind_mode=unbind_mode=0;
    pnp_mode=0;pending_pnp=0;queued=0;
    send_answer=request_answer=reset_answer=NDIS_BIND_PENDING;hang_fn=0;start_refuse=false;pool_dry=false;receive_hold=1;
    binds=unbinds=close_completes=send_completes=request_completes=receives=receive_completes=0;
    statuses=status_completes=receive_packets=reset_completes=starts=halts=returned_count=0;memset(pnp_events,0,sizeof(pnp_events));
    lower_sends=lower_requests=lower_resets=0;
    assert(ndis_bind_init(&e,&ops));e.buffers.create=m_buffer;e.buffers.destroy=m_buffer_free;
    medium_array=scratch(8);wr32(medium_array,5);wr32(medium_array+4,0);   /* 802.5 first: the adapter's 802.3 is index 1 */
    virtual_name=wide("\\Device\\{VIRT-1}");device_context_area=scratch(16);
}
static void round34_eight_member_capacity(void)
{
    fresh();
    for(unsigned i=0;i<9;i++) {
        char name[80];snprintf(name,sizeof(name),"\\Device\\{TEAM-%u}",i);
        assert(ndis_bind_adapter_add(&e,i,name,0,0x2000000u+i*0x10000u,0x77+i));
        assert(ndis_bind_adapter_running(&e,i,true));
    }
    /* Eight physical ports plus the virtual team adapter coexist. */
    for(unsigned i=0;i<9;i++) assert(e.adapter[i].live && e.adapter[i].running);
    puts("PASS round 34 eight physical team ports plus the virtual adapter");
}
static void round34_query_remove(void)
{
    for(unsigned mode=0;mode<4;mode++) {
        fresh();
        assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
        assert(reg(make_chars(5,"Removal",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);
        settle();pnp_mode=mode;uint32_t status=0;
        assert(ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_QUERY_REMOVE,&status)==-EAGAIN);
        settle();
        if(mode==2) {
            assert(pending_pnp && ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_QUERY_REMOVE,&status)==-EAGAIN);
            clock_us+=2*NDIS_BIND_PENDING_US;assert(ndis_bind_poll(&e)!=-EIO && !faulted[0]);
            assert(ndis_bind_complete_pnp(&e,NDIS_BIND_SUCCESS,open_handle,pending_pnp)==0);
        }
        assert(ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_QUERY_REMOVE,&status)==1);
        assert(status==(mode==1?NDIS_BIND_FAILURE:NDIS_BIND_SUCCESS) && pnp_events[2]==1 && !unbinds);
        assert(ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_CANCEL_REMOVE,&status)==-EAGAIN);settle();
        assert(ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_CANCEL_REMOVE,&status)==1 && !status && pnp_events[3]==1);
        assert(e.open[ndis_bind_open_index(&e,open_handle)].calls==0 && !faulted[0]);
        assert(ndis_bind_adapter_running(&e,0,false));settle();assert(unbinds==1);
    }
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"Hang",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();hang_fn=F_PNP;
    uint32_t status;assert(ndis_bind_pnp_step(&e,0,NDIS_NET_EVENT_QUERY_REMOVE,&status)==-EAGAIN);
    clock_us+=NDIS_BIND_CALL_US;assert(ndis_bind_poll(&e)==-EIO && !strcmp(faulted,"ndis-bind-handler-hang"));
    puts("PASS round 34 protocol query-remove, veto, cancel, early and deferred completion, dispatch hang containment");
}
static void round34_vxd_protocol(void)
{
    for(unsigned pass=0;pass<9;pass++) {
        unsigned major=3+pass%3;fresh();vxd_fixture=true;
        assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
        uint32_t chars=scratch(106),name=scratch(16),out=scratch(8);
        assert(m_write(0,name,"VxDProtocol",12));
        uint8_t raw[106]={0};raw[0]=(uint8_t)major;raw[1]=major==3?10:0;
        /* Golden Win9x offsets from the original PELDR translator, not
         * offsetof of the host's NT table. */
        uint32_t callbacks[]={FN(F_OPEN_COMPLETE),FN(F_CLOSE_COMPLETE),FN(F_SEND_COMPLETE),FN(F_TRANSFER_COMPLETE),
            FN(F_RESET_COMPLETE),FN(F_REQUEST_COMPLETE),FN(F_RECEIVE),FN(F_RECEIVE_COMPLETE),FN(F_STATUS),FN(F_STATUS_COMPLETE),
            FN(F_BIND),FN(F_UNBIND),FN(F_UNLOAD)};
        memcpy(raw+6,callbacks,52);memcpy(raw+62,&name,4); /* counts deliberately zero: original reads ASCIIZ */
        if(major>=4) { uint32_t fn=FN(F_RECEIVE_PACKET);memcpy(raw+66,&fn,4);fn=FN(F_PNP);memcpy(raw+70,&fn,4); }
        if(major==5) { uint32_t reserved[4]={1,2,3,4};memcpy(raw+74,reserved,16); }
        assert(m_write(0,chars,raw,106));unsigned bytes=major==3?66:major==4?74:106;
        assert(!ndis_bind_vxd_register_protocol(&e,out,out+4,chars,bytes-1) && rd32(out)==NDIS_BIND_BAD_CHARACTERISTICS);
        assert(!ndis_bind_vxd_register_protocol(&e,out,out+4,chars,bytes) && !rd32(out));protocol_handle=rd32(out+4);
        assert(e.protocol[0].vxd && e.protocol[0].chars.bind==FN(F_BIND) && e.protocol[0].chars.unload==FN(F_UNLOAD));
        assert(e.protocol[0].chars.name_buffer==name && e.protocol[0].chars.receive_packet==(major>=4?FN(F_RECEIVE_PACKET):0));
        settle();assert(binds==1 && ndis_bind_vxd_open(&e,open_handle) && rd32(open_handle+16)==open_handle && rd32(open_handle+0x3c)==FN(F_V_SEND));
        assert(!strcmp(bound_device,"\\Device\\{PHYS-0}") && strstr(bound_path,"VXDPROTOCOL"));
        uint8_t frame[60]={0};frame[12]=8;
        uint32_t packet=make_packet(frame,sizeof(frame),NDIS_BIND_SUCCESS),buffer=rd32(packet+8);
        uint32_t data=rd32(buffer+12),small[4]={0,data,0,60};assert(m_write(0,buffer,small,16));
        pool_dry=true;assert(ndis_bind_send(&e,open_handle,packet)==NDIS_BIND_RESOURCES && e.live && !lower_sends);pool_dry=false;
        assert(ndis_bind_send(&e,open_handle,packet)==NDIS_BIND_PENDING && last_send!=packet);
        uint32_t copy=last_send,mdl=rd32(copy+8);assert(rd32(mdl+20)==60 && rd32(mdl+12)!=data);
        assert(ndis_bind_send_complete(&e,0,copy,NDIS_BIND_SUCCESS));settle();assert(send_completes==1 && last_complete_packet==packet);
        uint32_t incoming=make_packet(frame,sizeof(frame),NDIS_BIND_SUCCESS);
        assert(ndis_bind_indicate_packets(&e,0,&incoming,1));settle();
        assert(got_packet && got_packet!=incoming);
        if(major>=4) assert(rd32(rd32(got_packet+8)+12)==60);
        if(major>=4) {
            uint32_t array=scratch(4);wr32(array,got_packet);assert(!ndis_bind_return_packets(&e,array,1) && returned_last==incoming);
        }
        if(pass>=3 && pass<6) {
            int before=allocations;assert(ndis_bind_send(&e,open_handle,packet)==NDIS_BIND_PENDING && allocations==before+2);
            buffer_busy=true;assert(!ndis_bind_send_complete(&e,0,last_send,NDIS_BIND_SUCCESS) && !e.live);
            assert(!strcmp(faulted,"ndis-packet-abi-mdl-owned") && allocations==before+2 && e.sent[0].copy && e.sent[0].mdl && e.sent[0].live);
            continue; /* retained mock backing belongs to the fenced host */
        }
        if(pass>=6) {
            wr32(buffer,buffer);int before=allocations;
            assert(ndis_bind_send(&e,open_handle,packet)==NDIS_BIND_FAILURE && !e.live && allocations==before);
            assert(!strcmp(faulted,"ndis-packet-abi-cycle"));continue;
        }
        uint32_t unloads[NDIS_BIND_PROTOCOLS];
        assert(ndis_bind_protocol_owner(&e,protocol_handle,1) && ndis_bind_owner_unloads(&e,1,unloads)==1 && unloads[0]==FN(F_UNLOAD));
        assert(ndis_bind_owner_release(&e,1));settle();assert(unbinds==1 && ndis_bind_owner_quiet(&e,1));
        assert(ndis_bind_owner_drop(&e,1)==1 && !faulted[0]);
    }
    fresh();uint32_t chars=scratch(66),out=scratch(8);uint8_t version[2]={3,0};assert(m_write(0,chars,version,2));
    assert(!ndis_bind_vxd_register_protocol(&e,out,out+4,chars,66) && rd32(out)==NDIS_BIND_BAD_VERSION);
    puts("PASS round 34 Win9x 3.10/4/5 tables, ANSI hot binding, open offsets and protocol unload ownership");
}
int main(void)
{
    round34_vxd_protocol();
    round34_eight_member_capacity();
    round34_query_remove();
    static const uint8_t frame[60]={1,2,3,4,5,6,7,8,9,10,11,12,0x08,0x00,0x45,0,0,46};
    /* ---- registration checks ---- */
    fresh();
    uint32_t h;
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    uint32_t bad=make_chars(6,"ians",true,true);
    assert(reg(bad,108,&h)==NDIS_BIND_BAD_VERSION && !h);
    uint32_t chars=make_chars(5,"iANSProtocol",true,true);
    assert(reg(chars,100,&h)==NDIS_BIND_BAD_CHARACTERISTICS && !h);                       /* shorter than NDIS 5.0's 108 */
    wr32(chars+16,FN(F_BOGUS));                                                          /* SendComplete outside the image */
    assert(reg(chars,108,&h)==NDIS_BIND_BAD_CHARACTERISTICS);
    wr32(chars+16,FN(F_SEND_COMPLETE));
    assert(!binds && !queued);
    /* ---- the IM driver's DriverEntry: layered miniport, protocol, association ---- */
    uint32_t mpc=make_mp_chars(5,1),out=scratch(4);
    assert(ndis_bind_im_register(&e,0x5000,mpc,124,out)==NDIS_BIND_SUCCESS && (im_handle=rd32(out)));
    assert(ndis_bind_im_register(&e,0x5000,mpc,124,out)==NDIS_BIND_FAILURE);              /* one layered miniport */
    uint32_t mp3=make_mp_chars(3,0);assert(ndis_bind_im_register(&e,0x5000,mp3,60,out)==NDIS_BIND_FAILURE);
    assert(ndis_bind_instance_add(&e,"\\Device\\{VIRT-1}",0) && ndis_bind_instance_add(&e,"\\Device\\{VIRT-2}",0));
    assert(!ndis_bind_instance_add(&e,"\\device\\{virt-1}",0));                          /* names are case-insensitive */
    assert(reg(chars,108,&protocol_handle)==NDIS_BIND_SUCCESS && protocol_handle);
    assert(reg(chars,108,&h)==NDIS_BIND_FAILURE);                                         /* the same protocol twice */
    assert(ndis_bind_im_associate(&e,im_handle,protocol_handle)==0 && !faulted[0]);
    assert(!binds);                                                                      /* the binds run after DriverEntry */
    settle();
    assert(binds==1 && !strcmp(bound_device,"\\Device\\{PHYS-0}") &&
           !strcmp(bound_path,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\IANSPROTOCOL\\Parameters\\Adapters\\{PHYS-0}"));
    assert(pnp_events[NDIS_NET_EVENT_BINDS_COMPLETE]==1 && open_handle && ndis_bind_open_index(&e,open_handle)>=0);
    /* The open block: macro handlers, the binding handle, the adapter's blocks. */
    struct ndis_open32 ob;assert(m_read(0,open_handle,&ob,sizeof(ob)));
    assert(ob.binding_handle==open_handle && ob.miniport_handle==0x2000000u && ob.adapter_context==0x77 &&
           ob.send==FN(F_V_SEND) && ob.send_packets==FN(F_V_SEND_PACKETS) && ob.transfer==FN(F_V_TRANSFER) &&
           ob.request==FN(F_V_REQUEST) && ob.reset==FN(F_V_RESET) && ob.receive_packet==FN(F_RECEIVE_PACKET) &&
           ob.protocol_context==0xc0de && ob.protocol_handle==protocol_handle && ob.bind_device_name);
    /* NdisOpenAdapter's refusals. */
    {
        uint32_t binding,selected;
        assert(open_adapter(protocol_handle,wide("\\Device\\{NONE}"),&binding,&selected)==NDIS_BIND_ADAPTER_NOT_FOUND);
        wr32(medium_array+4,5);
        assert(open_adapter(protocol_handle,wide("\\DEVICE\\{phys-0}"),&binding,&selected)==NDIS_BIND_UNSUPPORTED_MEDIA);
        wr32(medium_array+4,0);
        uint32_t o2=scratch(16);uint32_t a[11]={o2,o2+4,o2+8,o2+12,medium_array,2,0x1234,0,wide("\\Device\\{PHYS-0}"),0,0};
        assert(ndis_bind_open_adapter(&e,a)==0 && rd32(o2)==NDIS_BIND_FAILURE && rd32(o2+4)==NDIS_BIND_FAILURE);
    }
    /* ---- the virtual miniport: requested in the bind, started by PnP ---- */
    assert(e.instance[0].state==NDIS_IM_REQUESTED && !starts);
    assert(ndis_bind_im_initialize(&e,im_handle,virtual_name,0)==NDIS_BIND_NOT_ACCEPTED);
    uint32_t v2=wide("\\Device\\{VIRT-2}");
    assert(ndis_bind_im_initialize(&e,im_handle,v2,0)==NDIS_BIND_SUCCESS && ndis_bind_im_cancel(&e,im_handle,v2)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_im_cancel(&e,im_handle,v2)==NDIS_BIND_FAILURE && e.instance[1].state==NDIS_IM_CONFIGURED);
    assert(ndis_bind_instance_started(&e,"\\Device\\{VIRT-1}",true) && starts==1 && start_chars && start_bytes==124 &&
           start_context==device_context_area && e.instance[0].state==NDIS_IM_STARTING);
    assert(ndis_bind_im_cancel(&e,im_handle,virtual_name)==NDIS_BIND_FAILURE);              /* MiniportInitialize runs */
    assert(ndis_bind_instance_initialized(&e,0,0x3000000u,NDIS_BIND_SUCCESS) && e.instance[0].state==NDIS_IM_RUNNING);
    int va=e.instance[0].adapter;assert(va>0 && e.adapter[va].virtual_adapter && e.adapter[va].running);
    settle();assert(binds==1);                                                          /* never bound below its own IM */
    assert(ndis_bind_im_device_context(&e,0x3000000u)==device_context_area && !ndis_bind_im_device_context(&e,0x2000000u));
    assert(!ndis_bind_im_binding_context(&e,open_handle));                              /* a physical adapter's binding */
    uint32_t ev=scratch(NDIS_PNP_EVENT_BYTES);wr32(ev,NDIS_NET_EVENT_SET_POWER);
    assert(ndis_bind_im_notify_pnp(&e,0x3000000u,ev)==NDIS_BIND_SUCCESS && ndis_bind_im_notify_pnp(&e,0x2000000u,ev)==NDIS_BIND_FAILURE);
    wr32(ev,99);assert(ndis_bind_im_notify_pnp(&e,0x3000000u,ev)==NDIS_BIND_NOT_SUPPORTED);
    /* ---- requests ---- */
    uint32_t req=scratch(100),buf=scratch(16),st=scratch(4);
    uint32_t r[6]={0,0x00010106,buf,16,0,0};assert(m_write(0,req+16,r,24));
    assert(ndis_bind_request_service(&e,st,open_handle,req)==NDIS_BIND_PENDING && rd32(st)==NDIS_BIND_PENDING && lower_requests==1 &&
           !last_set && last_oid==0x00010106 && last_buffer==buf && last_bytes==16);
    uint32_t req2=scratch(100);uint32_t r2[6]={1,0x0001010e,buf,4,0,0};assert(m_write(0,req2+16,r2,24));
    assert(ndis_bind_request_service(&e,st,open_handle,req2)==NDIS_BIND_PENDING && rd32(st)==NDIS_BIND_PENDING && lower_requests==1);   /* queued */
    assert(ndis_bind_request_complete(&e,0,NDIS_BIND_SUCCESS,4,0) && lower_requests==2 && last_set);
    settle();assert(request_completes==1 && last_complete_packet==req && rd32(req+32)==4);
    assert(ndis_bind_request_complete(&e,0,NDIS_BIND_SUCCESS,4,0));settle();assert(request_completes==2);
    request_answer=NDIS_BIND_SUCCESS;
    assert(ndis_bind_request_service(&e,st,open_handle,req)==NDIS_BIND_SUCCESS && rd32(st)==NDIS_BIND_SUCCESS);settle();
    assert(request_completes==2);                                                        /* answered at once: no RequestComplete */
    uint32_t r3[1]={7};assert(m_write(0,req+16,r3,4));
    assert(ndis_bind_request_service(&e,st,open_handle,req)==NDIS_BIND_NOT_SUPPORTED && rd32(st)==NDIS_BIND_NOT_SUPPORTED);
    request_answer=NDIS_BIND_PENDING;
    /* ---- reset ---- */
    assert(ndis_bind_reset_service(&e,st,open_handle)==NDIS_BIND_PENDING && rd32(st)==NDIS_BIND_PENDING && lower_resets==1);
    assert(ndis_bind_reset_service(&e,st,open_handle)==NDIS_BIND_RESET_IN_PROGRESS && rd32(st)==NDIS_BIND_RESET_IN_PROGRESS);
    assert(ndis_bind_reset_complete(&e,0,NDIS_BIND_SUCCESS));settle();assert(reset_completes==1);
    /* ---- sends ---- */
    uint32_t p1=make_packet(frame,60,0),p2=make_packet(frame,60,0),p3=make_packet(frame,60,0);
    assert(ndis_bind_send(&e,open_handle,p1)==NDIS_BIND_PENDING && last_send==p1);
    assert(ndis_bind_send_complete(&e,0,p1,NDIS_BIND_SUCCESS));settle();
    assert(send_completes==1 && last_complete_packet==p1 && last_complete_status==NDIS_BIND_SUCCESS);
    send_answer=NDIS_BIND_SUCCESS;assert(ndis_bind_send(&e,open_handle,p2)==NDIS_BIND_SUCCESS);settle();assert(send_completes==1);
    uint32_t arr=scratch(12);wr32(arr,p1);wr32(arr+4,p2);wr32(arr+8,p3);
    send_answer=NDIS_BIND_FAILURE;assert(ndis_bind_send_packets(&e,open_handle,arr,3)==0);settle();
    assert(send_completes==4 && last_complete_status==NDIS_BIND_FAILURE);               /* SendPackets: each completes */
    send_answer=NDIS_BIND_PENDING;
    /* ---- status indications ---- */
    uint32_t sb=scratch(4);wr32(sb,0x01020304);
    assert(ndis_bind_status(&e,0,0x4001000bu,sb,4,false) && ndis_bind_status(&e,0,0,0,0,true));
    wr32(sb,0);settle();
    assert(statuses==1 && status_completes==1 && last_status_code==0x4001000bu && last_status_bytes==4 && last_status_data[0]==4);
    /* ---- receives: ReceivePacket holds one reference until NdisReturnPackets ---- */
    uint32_t rx1=make_packet(frame,60,0),rx2=make_packet(frame,60,NDIS_BIND_RESOURCES);
    uint32_t rxa[2]={rx1,rx2};
    assert(ndis_bind_indicate_packets(&e,0,rxa,2));
    assert(returned_count==1 && returned_last==rx2);                                     /* RESOURCES: back at once */
    settle();
    assert(receive_packets==1 && receives==1 && receive_completes==1 && !got_packet);    /* the copy, no packet */
    assert(returned_count==1);
    uint32_t ra=scratch(4);wr32(ra,rx1);assert(ndis_bind_return_packets(&e,ra,1)==0 && returned_count==2 && returned_last==rx1);
    /* A protocol that does not keep it: returned once the handler is done. */
    receive_hold=0;uint32_t rx3=make_packet(frame,60,0);assert(ndis_bind_indicate_packets(&e,0,&rx3,1));settle();
    assert(returned_count==3 && returned_last==rx3);
    /* ---- a second, NDIS 4.0 protocol with ReceiveHandler only, Linkage\Bind naming the adapter ---- */
    const char list[]="\\Device\\{PHYS-0}\0";
    assert(ndis_bind_protocol_linkage(&e,"Npf",list,sizeof(list)));
    uint32_t c4=make_chars(4,"Npf",false,true);uint32_t save=open_handle;
    assert(reg(c4,76,&second_handle)==NDIS_BIND_SUCCESS);
    protocol_handle=second_handle;im_handle=0;bind_mode=0;settle();
    uint32_t second_open=open_handle;open_handle=second_open;
    assert(binds==2 && second_open!=save && pnp_events[NDIS_NET_EVENT_BINDS_COMPLETE]==2);
    receive_hold=1;uint32_t rx4=make_packet(frame,60,0);got_packet=0;
    assert(ndis_bind_indicate_packets(&e,0,&rx4,1));settle();
    assert(got_packet==rx4 && receives==2 && receive_packets==3);                        /* NdisGetReceivedPacket inside ReceiveHandler */
    assert(!ndis_bind_get_received_packet(&e,second_open,rx4));                           /* outside it: none */
    wr32(ra,rx4);assert(ndis_bind_return_packets(&e,ra,1)==0 && returned_count==4);
    /* TransferData copies from the packet being indicated. */
    {
        uint32_t rx5=make_packet(frame,60,0),dst=make_packet(0,0,0),dmdl=rd32(dst+8),dbuf=scratch(32);
        uint32_t b[7]={0,28,0,dbuf,dbuf,32,0};assert(m_write(0,dmdl,b,28));
        assert(ndis_bind_indicate_packets(&e,0,&rx5,1));
        uint32_t done=scratch(4);uint32_t t[6]={second_open,rx5,0,10,dst,done};
        assert(ndis_bind_transfer(&e,t)==NDIS_BIND_SUCCESS && rd32(done)==10);
        uint8_t got[10];assert(m_read(0,dbuf,got,10) && got[0]==0x45 && got[3]==46);
        uint32_t t2[6]={second_open,0xdead,0,10,dst,done};assert(ndis_bind_transfer(&e,t2)==NDIS_BIND_FAILURE && !rd32(done));
        settle();wr32(ra,rx5);assert(ndis_bind_return_packets(&e,ra,1)==0);
    }
    /* ---- close with a send outstanding: pended, then CloseAdapterComplete ---- */
    assert(ndis_bind_send(&e,second_open,p1)==NDIS_BIND_PENDING);
    assert(ndis_bind_close_adapter(&e,st,second_open)==0 && rd32(st)==NDIS_BIND_PENDING);
    assert(ndis_bind_send(&e,second_open,p2)==NDIS_BIND_CLOSING);
    assert(ndis_bind_send_complete(&e,0,p1,NDIS_BIND_SUCCESS));settle();
    assert(close_completes==1 && ndis_bind_open_index(&e,second_open)<0);
    /* Deregistration: refused while bound, accepted after. */
    uint32_t ds=scratch(4);assert(ndis_bind_deregister_protocol(&e,ds,second_handle)==0 && rd32(ds)==NDIS_BIND_SUCCESS);
    /* ReEnumerate binds what is configured and unbound again after a re-registration. */
    assert(reg(c4,76,&second_handle)==NDIS_BIND_SUCCESS);protocol_handle=second_handle;settle();
    assert(binds==3);second_open=open_handle;
    assert(ndis_bind_deregister_protocol(&e,ds,second_handle)==0 && rd32(ds)==NDIS_BIND_FAILURE);
    assert(ndis_bind_close_adapter(&e,st,second_open)==0 && rd32(st)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_reenumerate(&e,second_handle)==0);settle();assert(binds==4);
    assert(ndis_bind_close_adapter(&e,st,open_handle)==0 && ndis_bind_deregister_protocol(&e,ds,second_handle)==0 && rd32(ds)==NDIS_BIND_SUCCESS);
    /* ---- the adapter stops: unbind; the IM halts its virtual miniport, then closes ---- */
    open_handle=save;protocol_handle=0;{ uint32_t any=0;for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(e.protocol[i].live) any=e.protocol[i].handle;protocol_handle=any; }
    im_handle=e.im.handle;
    assert(ndis_bind_adapter_running(&e,0,false));settle();
    assert(unbinds==1 && halts==1 && e.instance[0].state==NDIS_IM_HALTING && ndis_bind_open_index(&e,save)<0);
    assert(!e.adapter[va].running);
    assert(ndis_bind_instance_halted(&e,0) && e.instance[0].state==NDIS_IM_CONFIGURED && !e.adapter[va].live);
    assert(ndis_bind_im_deinitialize(&e,0x3000000u)==NDIS_BIND_FAILURE);
    assert(ndis_bind_idle(&e) && !faulted[0]);
    assert(ndis_bind_deregister_protocol(&e,ds,protocol_handle)==0 && rd32(ds)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_im_deregister(&e,im_handle)==0 && !e.im.live && !faulted[0]);
    /* Left allocated: the adapter's name string. */
    assert(allocations>0);
    assert(records>10 && lower_sends>=6);
    printf("PASS round 29 binding engine core\n");

    /* ---- pended and early bind completions ---- */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    chars=make_chars(5,"pend",true,true);bind_mode=1;
    assert(reg(chars,108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    assert(binds==1 && pending_bind_context && !pnp_events[NDIS_NET_EVENT_BINDS_COMPLETE]);
    assert(ndis_bind_complete_bind(&e,pending_bind_context,NDIS_BIND_SUCCESS,0)==0);settle();
    assert(pnp_events[NDIS_NET_EVENT_BINDS_COMPLETE]==1 && !faulted[0]);
    /* The unbind pends its close and itself; NdisCompleteUnbindAdapter after the close. */
    unbind_mode=3;assert(ndis_bind_adapter_running(&e,0,false));settle();
    assert(unbinds==1 && pending_unbind_context && ndis_bind_open_index(&e,open_handle)<0);
    assert(ndis_bind_poll(&e)==-EAGAIN);                                                 /* waits for the driver */
    assert(ndis_bind_complete_unbind(&e,pending_unbind_context,NDIS_BIND_SUCCESS)==0 && ndis_bind_poll(&e)==0 && !faulted[0]);
    /* Bind completed inside the handler that then returns PENDING. */
    bind_mode=3;assert(ndis_bind_adapter_running(&e,0,true));settle();
    assert(binds==2 && ndis_bind_poll(&e)==0 && !faulted[0]);
    /* A close the unbind handler pended: the unbind waits for CloseAdapterComplete. */
    unbind_mode=2;assert(ndis_bind_send(&e,open_handle,make_packet(frame,60,0))==NDIS_BIND_PENDING);
    uint32_t inflight=last_send;
    assert(ndis_bind_adapter_running(&e,0,false));settle();
    assert(ndis_bind_poll(&e)==-EAGAIN && !close_completes);
    assert(ndis_bind_send_complete(&e,0,inflight,NDIS_BIND_SUCCESS));settle();
    assert(close_completes==1 && ndis_bind_poll(&e)==0 && !faulted[0]);
    /* Bind completed inside the handler that then returns SUCCESS: a driver error. */
    bind_mode=5;assert(ndis_bind_adapter_running(&e,0,true));settle();
    assert(!strcmp(faulted,"ndis-complete-bind-unpended") && ndis_bind_poll(&e)==-EIO);
    printf("PASS round 29 pended binds\n");

    /* ---- containment: a hung bind handler, a pended bind never completed,
     * an unbind that leaves its binding open ---- */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    hang_fn=F_BIND;assert(reg(make_chars(5,"hang",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_poll(&e)==-EAGAIN);run();
    clock_us+=NDIS_BIND_CALL_US-1;assert(ndis_bind_poll(&e)==-EAGAIN && !faulted[0]);
    clock_us+=1;assert(ndis_bind_poll(&e)==-EIO && !strcmp(faulted,"ndis-bind-handler-hang"));
    assert(ndis_bind_send(&e,0x1234,0x5678)==NDIS_BIND_FAILURE);                         /* nothing runs after a fault */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    bind_mode=1;assert(reg(make_chars(5,"never",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    clock_us+=NDIS_BIND_PENDING_US;assert(ndis_bind_poll(&e)==-EIO && !strcmp(faulted,"ndis-bind-pended-hang"));
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"leaky",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    unbind_mode=1;assert(ndis_bind_adapter_running(&e,0,false));settle();
    assert(!strcmp(faulted,"ndis-unbind-left-open"));
    /* Driver errors are faults: a send of a packet already in flight, a
     * return of a packet nobody holds, a completion for an unknown context. */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"dup",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    uint32_t dp=make_packet(frame,60,0);
    assert(ndis_bind_send(&e,open_handle,dp)==NDIS_BIND_PENDING && ndis_bind_send(&e,open_handle,dp)==NDIS_BIND_FAILURE &&
           !strcmp(faulted,"ndis-send-twice"));
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"ret",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    ra=scratch(4);wr32(ra,0x4444);assert(ndis_bind_return_packets(&e,ra,1)==0 && !strcmp(faulted,"ndis-return-unheld"));
    fresh();
    assert(ndis_bind_complete_bind(&e,0x9999,0,0)==0 && !strcmp(faulted,"ndis-complete-bind-context"));
    /* A ProtocolReceivePacket that claims a negative count. */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"neg",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    receive_hold=0xffffffffu;uint32_t np=make_packet(frame,60,0);assert(ndis_bind_indicate_packets(&e,0,&np,1));settle();
    assert(!strcmp(faulted,"ndis-receive-packet-count"));
    /* An NDIS 3.0 protocol (no PnP binding) and pool exhaustion at registration. */
    fresh();
    { uint32_t dc=make_chars(4,"dry",true,true),dout=scratch(8);pool_dry=true;
      assert(ndis_bind_register_protocol(&e,dout,dout+4,dc,76)==0 && rd32(dout)==NDIS_BIND_RESOURCES && !rd32(dout+4));pool_dry=false; }
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(3,"Ndis3",false,false),56,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    assert(!binds && !faulted[0]);
    uint32_t b3,s3;assert(open_adapter(protocol_handle,wide("\\Device\\{PHYS-0}"),&b3,&s3)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_adapter_running(&e,0,false));settle();
    assert(ndis_bind_open_index(&e,b3)<0 && ndis_bind_idle(&e) && !faulted[0]);         /* torn down with the adapter */
    /* A virtual instance the host cannot start stays failed and can be requested again. */
    fresh();
    out=scratch(4);assert(ndis_bind_im_register(&e,0x5000,make_mp_chars(5,0),96,out)==NDIS_BIND_SUCCESS);im_handle=rd32(out);
    assert(ndis_bind_instance_add(&e,"\\Device\\{VIRT-1}",0) && ndis_bind_instance_started(&e,"\\Device\\{VIRT-1}",true));
    start_refuse=true;assert(ndis_bind_im_initialize(&e,im_handle,virtual_name,0)==NDIS_BIND_SUCCESS && e.instance[0].state==NDIS_IM_FAILED);
    start_refuse=false;assert(ndis_bind_im_initialize(&e,im_handle,virtual_name,0)==NDIS_BIND_SUCCESS && e.instance[0].state==NDIS_IM_STARTING);
    assert(ndis_bind_instance_initialized(&e,0,0x3100000u,NDIS_BIND_FAILURE) && e.instance[0].state==NDIS_IM_FAILED && !faulted[0]);
    printf("PASS round 29 binding containment\n");

    /* ---- fx-ndis round 32: a new adapter binds every registered protocol at
     * once (NDIS calls ProtocolBindAdapter on each adapter arrival) ---- */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"Arrive",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();
    assert(binds==1 && !strcmp(bound_device,"\\Device\\{PHYS-0}"));
    assert(ndis_bind_adapter_add(&e,1,"\\Device\\{PHYS-1}",0,0x2100000u,0x78) && ndis_bind_adapter_running(&e,1,true));
    settle();assert(binds==2 && !strcmp(bound_device,"\\Device\\{PHYS-1}") && !faulted[0]);
    printf("PASS round 32 adapter arrival binds every protocol\n");

    /* ---- fx-ndis round 32 (decision 4, hot binding): one driver's protocols
     * leave: unbinds first, then ProtocolUnload (NDIS 4.0+), then its
     * registration goes with its code ---- */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"Leaving",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_protocol_owner(&e,protocol_handle,1) && !ndis_bind_protocol_owner(&e,0x4321,1) &&
           !ndis_bind_protocol_owner(&e,protocol_handle,NDIS_BIND_PROTOCOLS+1));
    settle();assert(binds==1 && !ndis_bind_owner_quiet(&e,1) && ndis_bind_owner_quiet(&e,0) && ndis_bind_owner_quiet(&e,2));
    uint32_t unloads[NDIS_BIND_PROTOCOLS];
    assert(ndis_bind_owner_unloads(&e,1,unloads)==1 && unloads[0]==FN(F_UNLOAD) && !ndis_bind_owner_unloads(&e,0,unloads));
    assert(ndis_bind_owner_release(&e,1));settle();
    assert(unbinds==1 && ndis_bind_owner_quiet(&e,1) && !faulted[0]);
    /* While it leaves, nothing binds it again: an adapter arriving, a re-enumeration. */
    assert(ndis_bind_adapter_running(&e,0,false) && ndis_bind_adapter_running(&e,0,true));settle();
    assert(ndis_bind_reenumerate(&e,protocol_handle)==0);settle();assert(binds==1);
    /* Still registered: ProtocolUnload is due; then the leftover registration is dropped. */
    assert(ndis_bind_owner_unloads(&e,1,unloads)==1 && ndis_bind_owner_drop(&e,1)==1);
    assert(!ndis_bind_owner_unloads(&e,1,unloads) && ndis_bind_owner_quiet(&e,1));
    { uint32_t ds=scratch(4);assert(ndis_bind_deregister_protocol(&e,ds,protocol_handle)==0 && rd32(ds)==NDIS_BIND_FAILURE); }
    /* The service's name stays: the same protocol registers again and binds. */
    assert(reg(make_chars(5,"Leaving",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);settle();assert(binds==2);
    /* A protocol that deregistered in its unbind path gets no ProtocolUnload. */
    { uint32_t ds=scratch(4);assert(ndis_bind_protocol_owner(&e,protocol_handle,1) && ndis_bind_owner_release(&e,1));settle();
      assert(ndis_bind_owner_quiet(&e,1) && ndis_bind_deregister_protocol(&e,ds,protocol_handle)==0 && rd32(ds)==NDIS_BIND_SUCCESS);
      assert(!ndis_bind_owner_unloads(&e,1,unloads) && !ndis_bind_owner_drop(&e,1)); }
    /* NDIS 3.0 characteristics have no UnloadHandler. */
    assert(reg(make_chars(3,"Ndis3",false,false),56,&second_handle)==NDIS_BIND_SUCCESS && ndis_bind_protocol_owner(&e,second_handle,3));
    assert(!ndis_bind_owner_unloads(&e,3,unloads) && ndis_bind_owner_drop(&e,3)==1 && !faulted[0]);
    /* An IM driver: its virtual miniport is halted with its protocol's unbind; quiet once halted; both dropped. */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    out=scratch(4);assert(ndis_bind_im_register(&e,0x5000,make_mp_chars(5,1),124,out)==NDIS_BIND_SUCCESS && (im_handle=rd32(out)));
    assert(ndis_bind_im_owner(&e,im_handle,2) && !ndis_bind_im_owner(&e,0x1234,2));
    assert(ndis_bind_instance_add(&e,"\\Device\\{VIRT-1}",0) && ndis_bind_instance_started(&e,"\\Device\\{VIRT-1}",true));
    assert(reg(make_chars(5,"iANSProtocol",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS);
    assert(ndis_bind_protocol_owner(&e,protocol_handle,2) && ndis_bind_im_associate(&e,im_handle,protocol_handle)==0);
    settle();assert(binds==1 && e.instance[0].state==NDIS_IM_STARTING);
    assert(ndis_bind_instance_initialized(&e,0,0x3000000u,NDIS_BIND_SUCCESS) && e.instance[0].state==NDIS_IM_RUNNING);
    assert(ndis_bind_owner_release(&e,2));settle();
    assert(unbinds==1 && e.instance[0].state==NDIS_IM_HALTING && halts==1 && !ndis_bind_owner_quiet(&e,2));
    assert(ndis_bind_instance_halted(&e,0) && ndis_bind_owner_quiet(&e,2));
    assert(ndis_bind_owner_unloads(&e,2,unloads)==1 && ndis_bind_owner_drop(&e,2)==2 && !e.im.live && e.im.protocol==-1);
    assert(e.instance[0].state==NDIS_IM_CONFIGURED && ndis_bind_idle(&e) && !faulted[0]);
    /* A pended unbind (its close pended too) holds the removal until NdisCompleteUnbindAdapter; one never
     * completed is the engine's contained hang. */
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"Slow",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS && ndis_bind_protocol_owner(&e,protocol_handle,1));
    settle();unbind_mode=3;pending_unbind_context=0;assert(ndis_bind_owner_release(&e,1));settle();
    assert(unbinds==1 && pending_unbind_context && !ndis_bind_owner_quiet(&e,1) && ndis_bind_poll(&e)==-EAGAIN);
    assert(ndis_bind_complete_unbind(&e,pending_unbind_context,NDIS_BIND_SUCCESS)==0 && ndis_bind_poll(&e)==0 && ndis_bind_owner_quiet(&e,1));
    fresh();
    assert(ndis_bind_adapter_add(&e,0,"\\Device\\{PHYS-0}",0,0x2000000u,0x77) && ndis_bind_adapter_running(&e,0,true));
    assert(reg(make_chars(5,"Never",true,true),108,&protocol_handle)==NDIS_BIND_SUCCESS && ndis_bind_protocol_owner(&e,protocol_handle,1));
    settle();unbind_mode=3;assert(ndis_bind_owner_release(&e,1));settle();assert(!ndis_bind_owner_quiet(&e,1));
    clock_us+=NDIS_BIND_PENDING_US;assert(ndis_bind_poll(&e)==-EIO && !strcmp(faulted,"ndis-bind-pended-hang"));
    printf("PASS round 32 protocol driver leaves: unbinds, no rebinding while it leaves, ProtocolUnload due only while "
           "registered (NDIS 4.0+), leftovers dropped, the IM's virtual miniport halted first, a pended unbind awaited, "
           "one never completed contained\n");
    return 0;
}
