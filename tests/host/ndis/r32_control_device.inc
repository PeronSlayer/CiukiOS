/* fx-ndis round 32 (lead decision 2 and the overlapped/IoCancelIrp item):
 * call 110's requests over a model host whose control device pends IRPs:
 * no time bound on a pended IRP, several requests in flight, CLEANUP then
 * CLOSE after the file object's last IRP, IoCancelIrp from CancelIo /
 * CancelIoEx / CancelSynchronousIo and from thread and process exit
 * (IoCancelThreadIo, the 5-minute disassociation), overlapped requests
 * collected with WAIT, a hung dispatch or cancel routine stopping the host.
 * Included by miniport_test.c after r31_control_device.inc (its harness).
 * "Another thread" is modelled by the wait hook: while a caller waits with
 * the table unlocked, the hook runs one scripted request of another thread
 * (the table is reentrant there, as the kernel's mutex is released). */
enum { C32_DISPATCH=0x780,C32_CANCEL=0x790,C32_CANCEL_HANG=0x7a0,C32_CANCEL_KEEP=0x7b0,C32_HANG=0x7c0 };
enum { C32_NOW=0x900,C32_PEND=0x901,C32_PEND_IGNORE=0x902 };
#define C32_CODE(f) ((0x12u<<16)|((uint32_t)(f)<<2))
#define C32_CANCELLED 0xc0000120u
static struct { uint32_t routine,args[2],token;bool live; } r32q[8];
static uint32_t c32_tokens,c32_clock_base;
static struct { uint32_t irp,file;bool live,ignore; } c32_queue[24];
static unsigned c32_creates,c32_ioctls,c32_cleanups,c32_closes,c32_cancels,c32_stops,c32_records;
static char c32_log[256],c32_why[64];
static uint64_t c32_clock,c32_complete_at,c32_interrupt_at;
static bool c32_interrupt,c32_in_other,c32_kicked;
static void (*c32_other)(void);
static void c32_note(const char *what) { size_t n=strlen(c32_log);snprintf(c32_log+n,sizeof(c32_log)-n,"%s,",what); }
static uint32_t c32_word(uint32_t at) { uint32_t v;assert(rd(0,at,&v,4));return v; }
static unsigned c32_queued(void) { unsigned n=0;for(unsigned i=0;i<24;i++) n+=c32_queue[i].live;return n; }
/* The driver completes its first queued IRP (from its DPC, say). */
static void c32_complete_first(uint32_t status)
{
    for(unsigned i=0;i<24;i++) if(c32_queue[i].live) {
        const uint32_t irp=c32_queue[i].irp,zero=0;c32_queue[i].live=false;
        assert(wr(0,irp+0x38,&zero,4));                                 /* IoSetCancelRoutine(Irp, NULL) */
        uint32_t io[2];assert(rd(0,irp+0x18,io,8));r25_complete(irp,status,io[1]);c32_note("done");return;
    }
    assert(0);
}
static void c32_events(void)
{
    if(c32_complete_at && c32_clock>=c32_complete_at) { c32_complete_at=0;c32_complete_first(0); }
    if(c32_interrupt_at && c32_clock>=c32_interrupt_at) { c32_interrupt_at=0;c32_interrupt=true; }
}
/* The emulated driver (a passthru-style IM's control device). */
static uint32_t c32_dispatch(uint32_t device,uint32_t irp)
{
    const uint32_t at=c32_word(irp+0x60);uint8_t st[0x24];assert(rd(0,at,st,0x24) && pe_u32(st+0x14)==device);
    const uint32_t file=pe_u32(st+0x18);
    switch(st[0]) {
    case 0x00: c32_creates++;c32_note("create");r25_complete(irp,0,0);return 0;
    case 0x0e: {
        c32_ioctls++;
        const uint32_t function=(pe_u32(st+0xc)>>2)&0xfffu,out=pe_u32(st+4),system=c32_word(irp+0xc);
        if(out) { uint8_t data[8]={0x77,0x78,0x79,0x7a};assert(out<=8 && wr(0,system,data,out)); }
        if(function==C32_NOW) { c32_note("now");r25_complete(irp,0,out);return 0; }
        assert(function==C32_PEND || function==C32_PEND_IGNORE);
        unsigned i=0;while(i<24 && c32_queue[i].live) i++;
        assert(i<24);
        c32_queue[i]=(__typeof__(c32_queue[0])){.irp=irp,.file=file,.live=true,.ignore=function==C32_PEND_IGNORE};
        uint8_t control=st[3]|1u;assert(wr(0,at+3,&control,1));     /* IoMarkIrpPending */
        uint32_t io[2]={0,out},routine=function==C32_PEND?0x100000+C32_CANCEL:0;
        assert(wr(0,irp+0x18,io,8) && wr(0,irp+0x38,&routine,4));      /* IoSetCancelRoutine */
        c32_note("pend");return 0x103u;
    }
    case 0x12: {
        /* DispatchCleanup: every cancelable IRP queued for this file object
         * is completed STATUS_CANCELLED (Microsoft "DispatchCleanup Routines"). */
        c32_cleanups++;c32_note("cleanup");
        for(unsigned i=0;i<24;i++) if(c32_queue[i].live && c32_queue[i].file==file && !c32_queue[i].ignore) {
            const uint32_t q=c32_queue[i].irp,zero=0;c32_queue[i].live=false;
            assert(wr(0,q+0x38,&zero,4));r25_complete(q,C32_CANCELLED,0);c32_note("cleaned");
        }
        r25_complete(irp,0,0);return 0;
    }
    case 0x02:
        for(unsigned i=0;i<24;i++) assert(!c32_queue[i].live || c32_queue[i].file!=file);   /* no IRP holds the file object */
        c32_closes++;c32_note("close");r25_complete(irp,0,0);return 0;
    }
    assert(0);return 0;
}
/* The cancel routine: DISPATCH_LEVEL with the cancel spin lock held,
 * CancelIrql APC_LEVEL; it releases the lock, dequeues and completes. */
static uint32_t c32_cancel(uint32_t device,uint32_t irp,bool keep)
{
    (void)device;uint8_t cancel,cancel_irql;uint32_t routine;
    assert(h.irql==2 && services.cancel_lock);
    assert(rd(0,irp+0x24,&cancel,1) && cancel==1 && rd(0,irp+0x25,&cancel_irql,1) && cancel_irql==1);
    assert(rd(0,irp+0x38,&routine,4) && !routine);                     /* exchanged with NULL */
    c32_cancels++;c32_note("cancel");
    if(keep) return 0;                                                  /* returns holding the lock */
    uint32_t a=cancel_irql;assert(nt_op(110,&a,1)==0 && h.irql==1 && !services.cancel_lock);
    for(unsigned i=0;i<24;i++) if(c32_queue[i].live && c32_queue[i].irp==irp) c32_queue[i].live=false;
    r25_complete(irp,C32_CANCELLED,0);return 0;
}
static struct ndis_nt_services *c32_services(void *c,unsigned host,uint32_t *generation)
{ (void)c;if(host || !ndis_host_live(&h)) return 0;*generation=h.generation;return &services; }
static int c32_call(void *c,unsigned host,uint32_t routine,const uint32_t args[2],uint32_t *token)
{
    (void)c;assert(!host);
    for(unsigned i=0;i<8;i++) if(!r32q[i].live) {
        r32q[i]=(__typeof__(r32q[0])){.routine=routine,.args={args[0],args[1]},.token=++c32_tokens,.live=true};
        *token=r32q[i].token;return 1;
    }
    return 0;
}
/* The host takes the call (ndis_host_take: the IRQL of its kind, then the
 * NT runtime's start hook), runs it, and completes it (the IRQL stack must
 * be where it started, else the host stops). */
static int c32_result(void *c,unsigned host,uint32_t token,uint32_t *status)
{
    (void)c;assert(!host);
    for(unsigned i=0;i<8;i++) if(r32q[i].live && r32q[i].token==token) {
        const uint32_t routine=r32q[i].routine-0x100000;
        if(routine==C32_HANG || routine==C32_CANCEL_HANG) return 0;     /* never returns */
        r32q[i].live=false;
        const uint8_t saved=h.irql;const unsigned depth=r.irql_depth;
        h.irql=0;ndis_nt_dpc_started(&r,token);
        if(routine==C32_DISPATCH) *status=c32_dispatch(r32q[i].args[0],r32q[i].args[1]);
        else *status=c32_cancel(r32q[i].args[0],r32q[i].args[1],routine==C32_CANCEL_KEEP);
        if(r.irql_depth!=depth) {                                       /* ndis_host_complete refuses it */
            r.irql_depth=depth;h.irql=saved;ndis_host_stop(&h,"callback-irql",0,r32q[i].routine,0);return 0;
        }
        h.irql=saved;return 1;
    }
    return 0;
}
static void c32_poll(void *c,unsigned host) { (void)c;(void)host;c32_events(); }
static void c32_stop(void *c,unsigned host,const char *why,uint32_t routine)
{ (void)c;(void)host;c32_stops++;snprintf(c32_why,sizeof(c32_why),"%s",why);ndis_host_stop(&h,why,0,routine,0); }
static uint64_t c32_now(void *c) { (void)c;return c32_clock; }
static void c32_sleep(void *c) { (void)c;c32_clock+=1000;c32_events(); }
static int c32_wait(void *c,bool (*ready)(void *),void *arg,uint64_t due)
{
    (void)c;
    for(unsigned i=0;i<2000000;i++) {
        if(ready(arg)) return 1;
        if(c32_interrupt) return 0;
        if(due!=UINT64_MAX && c32_clock>=due) return 1;
        if(c32_other && !c32_in_other) { void (*f)(void)=c32_other;c32_other=0;c32_in_other=true;f();c32_in_other=false;continue; }
        c32_clock+=1000;c32_events();
    }
    assert(!"model wait without progress");return 0;
}
static void c32_record(void *c,unsigned host,const char *what) { (void)c;(void)host;c32_records++;c32_note(what); }
static void c32_kick(void *c) { (void)c;c32_kicked=true; }
static const struct ndis_control_env c32_env={.hosts=1,.services=c32_services,.call=c32_call,.result=c32_result,.poll=c32_poll,
    .stop=c32_stop,.now=c32_now,.sleep=c32_sleep,.wait=c32_wait,.kick=c32_kick,.record=c32_record};
static struct ndis_control c32_table;
static uint32_t c32_device,c32_block;
static void c32_setup(void)
{
    r31_setup();
    memset(&c32_table,0,sizeof(c32_table));memset(r32q,0,sizeof(r32q));memset(c32_queue,0,sizeof(c32_queue));
    c32_creates=c32_ioctls=c32_cleanups=c32_closes=c32_cancels=c32_stops=c32_records=0;c32_log[0]=c32_why[0]=0;
    c32_clock=5000000;c32_complete_at=c32_interrupt_at=0;c32_interrupt=c32_in_other=c32_kicked=false;c32_other=0;
    memset(r.raised,0,sizeof(r.raised));services.cancel_lock=false;
    uint32_t at=ndis_nt_pool(&r,0,28*4,0x4d),m[28];assert(at);
    for(unsigned i=0;i<28;i++) m[i]=0x100000+C32_DISPATCH;
    assert(wr(0,at,m,sizeof(m)));
    assert(r31_registered(mp.wrapper,"\\Device\\Ans","\\DosDevices\\Ans",at,&c32_device,&c32_block)==NDIS_SUCCESS);
}
static int c32_exec(struct ndis_control_io *io) { return ndis_control_execute(&c32_table,&c32_env,io); }
static uint32_t c32_open(uint32_t owner,uint32_t thread,bool overlapped)
{
    struct ndis_control_io io={.operation=CIUKI_NDIS_DEVICE_OPEN,.owner=owner,.thread=thread,.access=0xc0000000u,.share=3,
                               .flags=overlapped?CIUKI_NDIS_DEVICE_OVERLAPPED:0};
    snprintf(io.name,sizeof(io.name),"ANS");
    assert(c32_exec(&io)==0 && io.handle && !io.status);return io.handle;
}
static int c32_ioctl(uint32_t k,uint32_t owner,uint32_t thread,unsigned function,uint8_t *out,uint32_t out_bytes,struct ndis_control_io *io)
{
    *io=(struct ndis_control_io){.operation=CIUKI_NDIS_DEVICE_IOCTL,.owner=owner,.thread=thread,.handle=k,.code=C32_CODE(function),
                                 .output=out,.output_bytes=out_bytes,.user_output=0x7000};
    return c32_exec(io);
}
static int c32_close(uint32_t k,uint32_t owner,uint32_t thread)
{ struct ndis_control_io io={.operation=CIUKI_NDIS_DEVICE_CLOSE,.owner=owner,.thread=thread,.handle=k};return c32_exec(&io); }
static int c32_cancel_op(uint32_t operation,uint32_t owner,uint32_t thread,uint32_t k,uint32_t request,uint32_t flags,uint32_t target,uint32_t *status)
{
    struct ndis_control_io io={.operation=operation,.owner=owner,.thread=thread,.handle=k,.request=request,.flags=flags,.target=target};
    int e=c32_exec(&io);*status=io.status;return e;
}
static int c32_collect(uint32_t owner,uint32_t request,uint8_t *out,uint32_t bytes,struct ndis_control_io *io)
{
    *io=(struct ndis_control_io){.operation=CIUKI_NDIS_DEVICE_WAIT,.owner=owner,.request=request,.output=out,.output_bytes=bytes};
    return c32_exec(io);
}
/* The background task: a pass per kick, and again when timed work is due. */
static unsigned c32_service(void)
{
    uint64_t due=UINT64_MAX;unsigned passes=0;
    for(;passes<16;passes++) {
        c32_kicked=false;
        const int timed=ndis_control_service(&c32_table,&c32_env,&due);
        if(!c32_kicked && (!timed || due>c32_clock)) break;
    }
    assert(passes<16);return passes;
}
static unsigned c32_live_requests(void) { unsigned n=0;for(unsigned i=0;i<NDIS_CONTROL_REQUESTS;i++) n+=c32_table.request[i].state!=NDIS_CR_FREE;return n; }
static unsigned c32_live_files(void) { unsigned n=0;for(unsigned i=0;i<NDIS_CONTROL_HANDLES;i++) n+=c32_table.handle[i].live;return n; }
/* Another thread's requests while the first one waits. */
static uint32_t c32_k2;
static unsigned c32_other_ok;
static void c32_other_ioctl_and_close(void)
{
    uint8_t out[4]={0};struct ndis_control_io io;
    assert(c32_ioctl(c32_k2,7,2,C32_NOW,out,4,&io)==0 && !io.status && io.written==4 && out[0]==0x77);
    assert(c32_close(c32_k2,7,2)==0);
    c32_other_ok++;
}
static uint32_t c32_k1;
static int c32_other_result;
static void c32_other_same_handle(void)
{
    /* A second synchronous request on the same handle waits for the file
     * object's lock; the waiting thread is torn down meanwhile. */
    uint8_t out[4];struct ndis_control_io io;const unsigned before=c32_ioctls;
    c32_interrupt_at=c32_clock+3000;
    c32_other_result=c32_ioctl(c32_k1,7,3,C32_NOW,out,4,&io);
    assert(c32_ioctls==before);                                        /* never dispatched */
    c32_interrupt=false;c32_complete_at=c32_clock+1000;c32_other_ok++;
}
static void c32_other_cancel_sync(void)
{
    uint32_t status;
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL_SYNC,7,9,0,0,0,4,&status)==0 && !status);
    c32_other_ok++;
}
static void round32_pended_requests(void)
{
    uint8_t out[4];struct ndis_control_io io;uint32_t status;
    /* 1. A synchronous request pended 10 s (five times the old 2 s bound):
     * the caller waits; no stop. */
    c32_setup();
    uint32_t k=c32_open(7,1,false);
    c32_complete_at=c32_clock+10000000u;const uint64_t start=c32_clock;
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && !io.status && io.written==4 && out[0]==0x77);
    assert(c32_clock-start>=10000000u && ndis_host_live(&h) && c32_stops==0 && c32_live_requests()==0);
    /* 2. While it waits, another thread's request and close on another
     * handle proceed (the table is not held). */
    c32_k2=c32_open(7,2,false);c32_other_ok=0;c32_other=c32_other_ioctl_and_close;
    c32_complete_at=c32_clock+50000;c32_log[0]=0;
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && !io.status && c32_other_ok==1);
    assert(!strcmp(c32_log,"pend,now,cleanup,close,done,"));
    /* 3. The same synchronous handle: a second request waits for the file
     * object's lock (IopLockFileObject); torn down while waiting, it never
     * reaches the driver. */
    c32_k1=k;c32_other_ok=0;c32_other=c32_other_same_handle;c32_complete_at=0;
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && !io.status && c32_other_ok==1 && c32_other_result==-EINTR);
    /* 4. CancelSynchronousIo from another thread: the cancel routine runs at
     * DISPATCH_LEVEL holding the cancel lock, the waiter gets STATUS_CANCELLED. */
    c32_other_ok=0;c32_other=c32_other_cancel_sync;c32_log[0]=0;
    assert(c32_ioctl(k,7,4,C32_PEND,out,4,&io)==0 && io.status==C32_CANCELLED && c32_other_ok==1 && c32_cancels==1);
    assert(!strcmp(c32_log,"pend,cancel,") && h.irql==0 && !services.cancel_lock && !c32_queued());
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL_SYNC,7,9,0,0,0,4,&status)==0 && status==0xc0000225u);  /* nothing waits */
    /* 5. Closing a synchronous handle: CLEANUP then CLOSE. */
    c32_log[0]=0;assert(c32_close(k,7,1)==0 && !strcmp(c32_log,"cleanup,close,") && c32_live_files()==0);
    assert(ndis_host_live(&h) && c32_stops==0);
    puts("PASS NDIS round 32 pended control IRPs: no time bound, other handles proceed, file-object lock, CancelSynchronousIo");
}
static void round32_overlapped(void)
{
    uint8_t out[4]={0};struct ndis_control_io io,w;uint32_t status;
    c32_setup();
    uint32_t k=c32_open(7,1,true);
    assert(services.control_open[0].live && (c32_word(services.control_open[0].file+0x2c)&2u)==0);   /* no FO_SYNCHRONOUS_IO */
    /* A request completed at once returns its result directly. */
    assert(c32_ioctl(k,7,1,C32_NOW,out,4,&io)==0 && !io.status && !io.request && io.written==4);
    /* A pended one returns STATUS_PENDING and its request; WAIT collects it
     * (the output it named), after the driver completed it. */
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && io.status==0x103u && io.request && !io.written);
    uint32_t a,b;assert(ndis_control_request_output(&c32_table,7,io.request,&a,&b)==0 && a==0x7000 && b==4);
    assert(ndis_control_request_output(&c32_table,8,io.request,&a,&b)==-ENOENT);
    memset(out,0,4);c32_complete_at=c32_clock+3000000u;
    assert(c32_collect(7,io.request,out,4,&w)==0 && !w.status && w.written==4 && out[0]==0x77 && c32_stops==0);
    assert(c32_collect(7,io.request,out,4,&w)==-ENOENT);
    /* CancelIoEx with the request's OVERLAPPED: the cancel routine runs; WAIT
     * then reads STATUS_CANCELLED. Nothing left: STATUS_NOT_FOUND. */
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,5,k,io.request,0,0,&status)==0 && !status && c32_cancels==1);
    assert(c32_collect(7,io.request,out,4,&w)==0 && w.status==C32_CANCELLED);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,5,k,0,0,0,&status)==0 && status==0xc0000225u);
    /* CancelIo: only the calling thread's requests, and it returns once they
     * completed; CancelIoEx(h, NULL) cancels the rest. */
    struct ndis_control_io p1,p2;
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&p1)==0 && c32_ioctl(k,7,2,C32_PEND,out,4,&p2)==0 && c32_queued()==2);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,1,k,0,CIUKI_NDIS_DEVICE_CANCEL_THREAD,0,&status)==0 && !status);
    assert(c32_cancels==2 && c32_queued()==1);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,1,k,0,CIUKI_NDIS_DEVICE_CANCEL_THREAD,0,&status)==0 && !status && c32_cancels==2);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,1,k,0,0,0,&status)==0 && !status && c32_cancels==3 && !c32_queued());
    assert(c32_collect(7,p1.request,out,4,&w)==0 && w.status==C32_CANCELLED && c32_collect(7,p2.request,out,4,&w)==0 && w.status==C32_CANCELLED);
    /* Close with a pended request: CLEANUP (the driver cancels the file
     * object's queued IRP), then CLOSE; the result is still collected. */
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    c32_log[0]=0;assert(c32_close(k,7,1)==0 && !strcmp(c32_log,"cleanup,cleaned,close,") && c32_live_files()==0);
    assert(c32_collect(7,io.request,out,4,&w)==0 && w.status==C32_CANCELLED && c32_live_requests()==0);
    /* A driver that ignores cancellation and CLEANUP: the close returns, the
     * CLOSE waits for the IRP, which the driver completes much later. */
    k=c32_open(7,1,true);
    assert(c32_ioctl(k,7,1,C32_PEND_IGNORE,out,4,&io)==0 && io.status==0x103u);
    c32_log[0]=0;assert(c32_close(k,7,1)==0 && !strcmp(c32_log,"cleanup,") && c32_live_files()==1);
    c32_service();assert(c32_closes==1 && c32_live_files()==1);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,1,k,io.request,0,0,&status)==0 && !status && c32_cancels==3);  /* no routine */
    c32_clock+=600000000u;c32_service();assert(c32_live_files()==1 && ndis_host_live(&h) && c32_stops==0);
    c32_complete_first(0);c32_service();
    assert(!strcmp(c32_log,"cleanup,done,close,") && c32_live_files()==0);
    assert(c32_collect(7,io.request,out,4,&w)==0 && !w.status);
    /* Thread exit: its pended request is cancelled (IoCancelThreadIo); its
     * result stays collectable by the process. */
    k=c32_open(7,1,true);
    assert(c32_ioctl(k,7,3,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    assert(ndis_control_thread_exit(&c32_table,&c32_env,7,3)==1);c32_service();assert(c32_cancels==4);
    assert(c32_collect(7,io.request,out,4,&w)==0 && w.status==C32_CANCELLED);
    /* Call slots: every one of the host's slots taken by a pended request;
     * the next request is answered STATUS_INSUFFICIENT_RESOURCES at once. */
    struct ndis_control_io many[NDIS_NT_CONTROL_CALLS];
    for(unsigned i=0;i<NDIS_NT_CONTROL_CALLS;i++) assert(c32_ioctl(k,7,1,C32_PEND,out,4,&many[i])==0 && many[i].status==0x103u);
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && io.status==0xc000009au && !io.request);
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,7,1,k,0,0,0,&status)==0 && !status && !c32_queued());
    for(unsigned i=0;i<NDIS_NT_CONTROL_CALLS;i++) assert(c32_collect(7,many[i].request,out,4,&w)==0 && w.status==C32_CANCELLED);
    /* The host stops with a pended request: WAIT reports the host's failure. */
    assert(c32_ioctl(k,7,1,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    ndis_host_stop(&h,"test-stop",0,0,0);ndis_nt_services_stop(&services);
    assert(c32_collect(7,io.request,out,4,&w)==-EIO && c32_live_requests()==0);
    c32_service();assert(c32_live_files()==0);
    puts("PASS NDIS round 32 overlapped control I/O: STATUS_PENDING and WAIT, CancelIoEx, CancelIo, CLEANUP then CLOSE, ignored cancel, thread exit, slots, host stop");
}
static void round32_exit_and_containment(void)
{
    uint8_t out[4];struct ndis_control_io io;
    /* Process exit with a synchronous request pended: the thread is torn
     * down (EINTR), IoCancelThreadIo calls the cancel routine, then the
     * handle's CLEANUP and CLOSE. */
    c32_setup();
    uint32_t k=c32_open(9,1,false),k2=c32_open(9,2,true);
    c32_interrupt_at=c32_clock+2000;
    assert(c32_ioctl(k,9,1,C32_PEND,out,4,&io)==-EINTR);c32_interrupt=false;
    assert(c32_ioctl(k2,9,2,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    c32_log[0]=0;
    assert(ndis_control_process_exit(&c32_table,&c32_env,9)==4);
    c32_service();
    assert(c32_cancels==2 && c32_cleanups==2 && c32_closes==2 && c32_live_files()==0 && c32_live_requests()==0);
    assert(!strncmp(c32_log,"cancel,cancel,cleanup,",22));
    /* A request the driver never completes and cannot cancel: after 5
     * minutes it is disassociated (logged, the host kept); the handle's
     * CLEANUP goes then, its CLOSE when the IRP finally completes. */
    k=c32_open(9,1,false);
    c32_interrupt_at=c32_clock+2000;
    assert(c32_ioctl(k,9,1,C32_PEND_IGNORE,out,4,&io)==-EINTR);c32_interrupt=false;
    assert(ndis_control_process_exit(&c32_table,&c32_env,9)==2);
    c32_log[0]=0;c32_service();assert(c32_cleanups==2 && c32_records==0);   /* cancels first */
    c32_clock+=NDIS_CONTROL_CANCEL_US-1000u;c32_service();assert(c32_records==0 && c32_cleanups==2);
    c32_clock+=2000u;c32_service();
    assert(c32_records==1 && c32_cleanups==3 && c32_closes==2 && ndis_host_live(&h) && c32_stops==0);
    assert(!strcmp(c32_log,"control-device-cancel-timeout,cleanup,"));
    c32_complete_first(0);c32_service();
    assert(c32_closes==3 && c32_live_files()==0 && c32_live_requests()==0);
    /* A dispatch routine that never returns still stops the host. */
    c32_setup();
    k=c32_open(9,1,true);
    { uint32_t at=ndis_nt_pool(&r,0,28*4,0x4d),m[28];for(unsigned i=0;i<28;i++) m[i]=0x100000+C32_HANG;
      assert(at && wr(0,at,m,sizeof(m)));memcpy(services.control[0].major,m,sizeof(m)); }
    assert(c32_ioctl(k,9,1,C32_NOW,out,4,&io)==-EIO && c32_stops==1 && !strcmp(c32_why,"control-device-dispatch-hang") && !ndis_host_live(&h));
    /* A cancel routine that never returns: a hang, the host stopped. */
    c32_setup();
    k=c32_open(9,1,true);
    assert(c32_ioctl(k,9,1,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    { const uint32_t irp=c32_queue[0].irp,routine=0x100000+C32_CANCEL_HANG;assert(wr(0,irp+0x38,&routine,4)); }
    uint32_t status;
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,9,1,k,io.request,0,0,&status)==-EIO && !strcmp(c32_why,"control-device-cancel-hang") && !ndis_host_live(&h));
    /* A cancel routine that returns holding the cancel spin lock: the host
     * stops (Microsoft: a Cancel routine cannot be holding it when it returns). */
    c32_setup();
    k=c32_open(9,1,true);
    assert(c32_ioctl(k,9,1,C32_PEND,out,4,&io)==0 && io.status==0x103u);
    { const uint32_t irp=c32_queue[0].irp,routine=0x100000+C32_CANCEL_KEEP;assert(wr(0,irp+0x38,&routine,4)); }
    assert(c32_cancel_op(CIUKI_NDIS_DEVICE_CANCEL,9,1,k,io.request,0,0,&status)==-EIO && !ndis_host_live(&h));
    services.cancel_lock=false;
    puts("PASS NDIS round 32 IoCancelThreadIo and containment: exit cancels then closes, 5-minute disassociation, dispatch and cancel hangs");
}
