/* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice / NdisMDeregisterDevice
 * through the real NDIS and NT services, and call 110's request sequence
 * (control_device.c) over a model host: OPEN / IOCTL (all four TransferTypes)
 * / CLOSE round trips, refusals, a hung dispatch routine and an IRP never
 * completed (each stops the host), a routine that returns without completing,
 * deregistration with an open handle, process-exit closes and teardown.
 * Included by miniport_test.c (its harness: memory, services, ns, mp, h). */
#include "src/kernel/ndis/control_device.h"
enum { C_CREATE=0x700,C_IOCTL=0x710,C_CLEANUP=0x720,C_CLOSE=0x730,C_ENTRY_PAD=0x740 };
static unsigned r31_creates,r31_ioctls,r31_cleanups,r31_closes,r31_stops,r31_queued;
static bool r31_hang,r31_pend,r31_no_complete,r31_fail_create,r31_never;
static uint32_t r31_pended,r31_last_access,r31_file;
static char r31_why[64];
static uint32_t r31_register(void *c,uint32_t driver,uint32_t name,uint32_t link,uint32_t majors,uint32_t *device,uint32_t *handle)
{ (void)c;return ndis_nt_control_register(&services,driver,name,link,majors,device,handle); }
static uint32_t r31_deregister(void *c,uint32_t handle) { (void)c;return ndis_nt_control_deregister(&services,handle); }
static bool r31_taken(void *c,const char *leaf) { (void)c;return !strcmp(leaf,"OtherHost"); }
/* The model host: one queued dispatch call at a time, run when the waiter asks. */
static struct { uint32_t routine,args[2],token,status;bool queued,done; } r31q;
static struct ndis_nt_services *r31_services(void *c,unsigned host,uint32_t *generation)
{ (void)c;if(host || !ndis_host_live(&h)) return 0;*generation=h.generation;return &services; }
static int r31_call(void *c,unsigned host,uint32_t routine,const uint32_t args[2],uint32_t *token)
{
    (void)c;assert(!host && !r31q.queued);r31_queued++;
    r31q=(__typeof__(r31q)){.routine=routine,.args={args[0],args[1]},.token=100+r31_queued,.queued=true};
    *token=r31q.token;return 1;
}
static uint32_t r31_word(uint32_t at) { uint32_t v;assert(rd(0,at,&v,4));return v; }
static void r31_complete(uint32_t irp,uint32_t status,uint32_t information) { r25_complete(irp,status,information); }
/* The driver's dispatch routines (as a passthru-style IM's PtDispatch). */
static uint32_t r31_dispatch(uint32_t device,uint32_t irp)
{
    const uint32_t at=r31_word(irp+0x60);uint8_t st[0x24];assert(rd(0,at,st,0x24));
    assert(pe_u32(st+0x14)==device);
    const uint32_t file=pe_u32(st+0x18);
    assert(file && r31_word(file+4)==device && r31_word(irp+0x64)==file);  /* FILE_OBJECT, OriginalFileObject */
    uint8_t mode;assert(rd(0,irp+0x20,&mode,1) && mode==1);             /* RequestorMode UserMode */
    switch(st[0]) {
    case 0x00: {
        r31_creates++;assert(r31q.routine==0x100000+C_CREATE);
        const uint32_t security=pe_u32(st+4);r31_last_access=r31_word(security+8);
        assert(pe_u32(st+8)==((1u<<24)|0x60u) && pe_u16(st+0xe)==3);
        if(r31_fail_create) { r31_complete(irp,0xc0000022u,0);return 0xc0000022u; }
        uint32_t context=0x5a5a0001;assert(wr(0,file+0xc,&context,4));r31_file=file;    /* FsContext */
        r31_complete(irp,0,0);return 0;
    }
    case 0x0e: {
        r31_ioctls++;assert(r31q.routine==0x100000+C_IOCTL && r31_word(file+0xc)==0x5a5a0001);
        const uint32_t out=pe_u32(st+4),in=pe_u32(st+8),code=pe_u32(st+0xc),type3=pe_u32(st+0x10);
        if(r31_hang) return 0;                                           /* never reached: hang keeps the call queued */
        if(r31_no_complete) return 0;                                    /* returns without completing */
        uint8_t data[64]={0};assert(out<=sizeof(data));
        const uint32_t in_read=in<sizeof(data)?in:(uint32_t)sizeof(data);   /* a large input: its head is checked */
        uint32_t written=0;
        switch(code&3u) {
        case 0: {                                                        /* METHOD_BUFFERED: in, then out, one buffer */
            const uint32_t system=r31_word(irp+0xc);assert(in || out?system!=0:system==0);
            if(in) assert(rd(0,system,data,in_read));
            for(uint32_t i=0;i<out;i++) data[i]=(uint8_t)(data[i]+1u);
            if(out) assert(wr(0,system,data,out));
            written=out;break;
        }
        case 1: case 2: {                                                /* IN/OUT_DIRECT: SystemBuffer + MDL */
            const uint32_t system=r31_word(irp+0xc),mdl=r31_word(irp+4);
            assert(mdl && r31_word(mdl+0x14)==out);                     /* ByteCount */
            const uint32_t mapped=r31_word(mdl+0xc);                     /* MappedSystemVa */
            if(in) assert(rd(0,system,data,in_read));
            uint8_t direct[64];assert(rd(0,mapped,direct,out));
            if((code&3u)==2) { for(uint32_t i=0;i<out;i++) direct[i]=(uint8_t)(direct[i]^0xffu);assert(wr(0,mapped,direct,out)); }
            else assert(direct[0]==0x42);                               /* IN_DIRECT: the caller's buffer as it was */
            written=(code&3u)==2?out:0;break;
        }
        default: {                                                       /* METHOD_NEITHER: user addresses */
            const uint32_t user=r31_word(irp+0x3c);
            assert(!r31_word(irp+0xc) && !r31_word(irp+4) && (!in || type3) && (!out || user));
            if(in) assert(rd(0,type3,data,in_read));
            for(uint32_t i=0;i<out;i++) data[i]=(uint8_t)(0x30u+i);
            if(out) assert(wr(0,user,data,out));
            written=out;break;
        }
        }
        if(r31_pend) {                                                   /* IoMarkIrpPending; completed later */
            uint8_t control=st[3]|1u;assert(wr(0,at+3,&control,1));
            r31_pended=irp;uint32_t io[2]={0,written};assert(wr(0,irp+0x18,io,8));return 0x103u;
        }
        r31_complete(irp,0,written);return 0;
    }
    case 0x12: r31_cleanups++;assert(r31q.routine==0x100000+C_CLEANUP);r31_complete(irp,0,0);return 0;
    case 0x02: r31_closes++;assert(r31q.routine==0x100000+C_CLOSE);r31_complete(irp,0,0);return 0;
    }
    assert(0);return 0;
}
static int r31_result(void *c,unsigned host,uint32_t token,uint32_t *status)
{
    (void)c;assert(!host && r31q.queued && token==r31q.token);
    if(r31_hang && r31q.routine==0x100000+C_IOCTL) return 0;           /* the routine never returns */
    if(!r31q.done) { r31q.status=r31_dispatch(r31q.args[0],r31q.args[1]);r31q.done=true; }
    *status=r31q.status;r31q.queued=false;return 1;
}
static unsigned r31_polls;
static uint64_t r31_clock,r31_late;   /* round 32: a pended IRP completed this many microseconds later */
static void r31_poll(void *c,unsigned host)
{
    (void)c;(void)host;r31_polls++;
    /* A pended IRP completes from the driver's DPC a few polls later. */
    if(r31_pended && !r31_never && r31_polls>=3 && r31_clock>=r31_late) {
        uint32_t io[2];assert(rd(0,r31_pended+0x18,io,8));uint32_t irp=r31_pended;r31_pended=0;r31_complete(irp,0,io[1]);
    }
}
static void r31_stop(void *c,unsigned host,const char *why,uint32_t routine)
{ (void)c;(void)host;(void)routine;r31_stops++;snprintf(r31_why,sizeof(r31_why),"%s",why);ndis_host_stop(&h,why,0,routine,0); }
static uint64_t r31_now(void *c) { (void)c;return r31_clock; }
static void r31_sleep(void *c) { (void)c;r31_clock+=1000; }
static const struct ndis_control_env r31_env={.hosts=1,.services=r31_services,.call=r31_call,.result=r31_result,.poll=r31_poll,
                                              .stop=r31_stop,.now=r31_now,.sleep=r31_sleep};
static struct ndis_control r31_table;
static int r31_open(const char *name,uint32_t access,uint32_t owner,uint32_t *handle,uint32_t *status)
{
    struct ndis_control_io io={.operation=CIUKI_NDIS_DEVICE_OPEN,.owner=owner,.access=access,.share=3};
    snprintf(io.name,sizeof(io.name),"%s",name);
    int e=ndis_control_execute(&r31_table,&r31_env,&io);*handle=io.handle;*status=io.status;return e;
}
static int r31_ioctl(uint32_t handle,uint32_t owner,uint32_t code,const void *in,uint32_t in_bytes,void *out,uint32_t out_bytes,struct ndis_control_io *io)
{
    *io=(struct ndis_control_io){.operation=CIUKI_NDIS_DEVICE_IOCTL,.owner=owner,.handle=handle,.code=code,
                                 .input=in,.input_bytes=in_bytes,.output=out,.output_bytes=out_bytes};
    return ndis_control_execute(&r31_table,&r31_env,io);
}
static int r31_close(uint32_t handle,uint32_t owner)
{ struct ndis_control_io io={.operation=CIUKI_NDIS_DEVICE_CLOSE,.owner=owner,.handle=handle};return ndis_control_execute(&r31_table,&r31_env,&io); }
static uint32_t r31_majors(bool cleanup)
{
    uint32_t at=ndis_nt_pool(&r,0,28*4,0x4d),m[28]={0};assert(at);
    m[0]=0x100000+C_CREATE;m[0x0e]=0x100000+C_IOCTL;m[0x02]=0x100000+C_CLOSE;if(cleanup) m[0x12]=0x100000+C_CLEANUP;
    assert(wr(0,at,m,sizeof(m)));return at;
}
static uint32_t r31_registered(uint32_t wrapper,const char *name,const char *link,uint32_t majors,uint32_t *device,uint32_t *handle)
{
    uint32_t out=ndis_nt_pool(&r,0,8,0x4f);assert(out);uint32_t zero[2]={0,0};assert(wr(0,out,zero,8));
    uint32_t a[6]={wrapper,r30_wide(name),r30_wide(link),majors,out,out+4};
    uint32_t status=svc(NDIS_OP_NdisMRegisterDevice,a,6);
    *device=r31_word(out);*handle=r31_word(out+4);return status;
}
static unsigned r31_live_devices(void) { unsigned n=0;for(unsigned i=0;i<NDIS_NT_DEVICES;i++) n+=services.device[i].live;return n; }
static void r31_reset(void)
{
    r31_creates=r31_ioctls=r31_cleanups=r31_closes=r31_stops=r31_queued=r31_polls=0;r31_why[0]=0;
    r31_hang=r31_pend=r31_no_complete=r31_fail_create=r31_never=false;r31_pended=0;r31_clock=1000000;r31_late=0;
    memset(&r31q,0,sizeof(r31q));memset(&r31_table,0,sizeof(r31_table));
}
static void r31_setup(void)
{
    r31_reset();r21_setup();services.link_taken=r31_taken;
    ns.ops.register_device=r31_register;ns.ops.deregister_device=r31_deregister;
    mp.driver_object=r23_driver();assert(ns.wrapper_open);
}
static void round31_register_device(void)
{
    /* NdisMRegisterDevice from the miniport's wrapper: a FILE_DEVICE_NETWORK
     * device with the NDIS_M_DEVICE_BLOCK as its extension, DO_DEVICE_HAS_NAME
     * and not initializing, outputs written; the name reachable as \\.\Passthru. */
    r31_setup();
    const uint32_t majors=r31_majors(true);uint32_t device,handle;const unsigned before=r31_live_devices();
    assert(r31_registered(mp.wrapper,"\\Device\\Passthru","\\DosDevices\\Passthru",majors,&device,&handle)==NDIS_SUCCESS);
    assert(device && handle==device+0xb8 && r31_live_devices()==before+1);
    uint8_t o[0xb8];assert(rd(0,device,o,0xb8) && pe_u16(o)==3 && pe_u32(o+8)==mp.driver_object && pe_u32(o+0x2c)==0x12 &&
                          !(pe_u32(o+0x1c)&0x80u) && (pe_u32(o+0x1c)&0x40u) && !(pe_u32(o+0x1c)&0x08u) && pe_u32(o+0x28)==handle);
    assert(r31_word(handle)==device && r31_word(handle+8)==0x100000+C_CREATE && r31_word(handle+8+0x12*4)==0x100000+C_CLEANUP);
    assert(r31_word(mp.driver_object+4)==device);                        /* heads its driver's DeviceObject list */
    assert(ndis_nt_control_find(&services,"PASSTHRU")==0 && ndis_nt_control_find(&services,"Other")<0);
    /* Collisions (device name, link, another host's link), an unreachable
     * link (recorded, not reachable), an empty name, a foreign wrapper. */
    uint32_t d2,h2;
    assert(r31_registered(mp.wrapper,"\\Device\\PASSTHRU","\\DosDevices\\Second",majors,&d2,&h2)==0xc0000035u && !d2 && !h2);
    assert(r31_registered(mp.wrapper,"\\Device\\Second","\\??\\passthru",majors,&d2,&h2)==0xc0000035u);
    assert(r31_registered(mp.wrapper,"\\Device\\Second","\\DosDevices\\OtherHost",majors,&d2,&h2)==0xc0000035u);
    assert(r31_registered(mp.wrapper,"\\Device\\Second","",majors,&d2,&h2)==0xc0000033u);
    assert(r31_registered(0x20dead,"\\Device\\Second","\\DosDevices\\Second",majors,&d2,&h2)==NDIS_NOT_SUPPORTED);
    assert(r31_registered(mp.wrapper,"\\Device\\Hidden","\\BaseNamedObjects\\Hidden",majors,&d2,&h2)==NDIS_SUCCESS);
    assert(ndis_nt_control_find(&services,"Hidden")<0 && services.control[1].live && !services.control[1].reachable);
    uint32_t dh[1]={h2};assert(svc(NDIS_OP_NdisMDeregisterDevice,dh,1)==NDIS_SUCCESS && !services.control[1].live);
    dh[0]=h2;assert(svc(NDIS_OP_NdisMDeregisterDevice,dh,1)==NDIS_FAILURE);   /* already gone */
    assert(ndis_host_live(&h) && r31_live_devices()==before+1);

    /* OPEN (IRP_MJ_CREATE with its FILE_OBJECT), IOCTL in the four
     * TransferTypes, CLOSE (CLEANUP then CLOSE). */
    uint32_t k,status;
    assert(r31_open("passthru",0xc0000000u,7,&k,&status)==0 && k && !status && r31_creates==1 && r31_last_access==0xc0000000u);
    assert(services.control_open[0].live && r31_word(device+4)==1);       /* the open's device reference */
    uint8_t in[8]={1,2,3,4,5,6,7,8},out[16];struct ndis_control_io io;
    memset(out,0xee,sizeof(out));
    const uint32_t buffered=(0x12u<<16)|(0x800u<<2)|0u,in_direct=buffered|1u,out_direct=buffered|2u,neither=buffered|3u;
    assert(r31_ioctl(k,7,buffered,in,8,out,12,&io)==0 && !io.status && io.information==12 && io.written==12);
    assert(out[0]==2 && out[7]==9 && out[8]==1 && out[11]==1 && out[12]==0xee);   /* input+1, zero tail +1 */
    memset(out,0x42,sizeof(out));
    assert(r31_ioctl(k,7,in_direct,in,4,out,8,&io)==0 && !io.status && io.written==0 && out[0]==0x42);
    assert(r31_ioctl(k,7,out_direct,in,4,out,8,&io)==0 && !io.status && io.written==8 && out[0]==(0x42^0xff) && out[8]==0x42);
    assert(r31_ioctl(k,7,neither,in,4,out,6,&io)==0 && !io.status && io.written==6 && out[0]==0x30 && out[5]==0x35);
    assert(r31_ioctl(k,7,buffered,0,0,0,0,&io)==0 && !io.status && io.written==0 && r31_ioctls==5);
    /* A pended IRP completed later (the caller waits for it). */
    r31_pend=true;memset(out,0,sizeof(out));
    assert(r31_ioctl(k,7,buffered,in,2,out,2,&io)==0 && !io.status && io.written==2 && out[0]==2 && out[1]==3 && !r31_pended);
    r31_pend=false;
    /* Refusals before the driver: another process's handle, an unknown
     * handle, an oversize buffer, an unknown name. */
    assert(r31_ioctl(k,8,buffered,in,2,out,2,&io)==-EBADF && r31_ioctl(k+1,7,buffered,in,2,out,2,&io)==-EBADF);
    static uint8_t big[NDIS_NT_CONTROL_BUFFER+1];
    assert(r31_ioctl(k,7,buffered,big,sizeof(big),out,2,&io)==-E2BIG);
    assert(r31_ioctl(k,7,buffered,in,2,big,sizeof(big),&io)==-E2BIG);
    { uint32_t k2,s2;assert(r31_open("Nothing",0,7,&k2,&s2)==-ENOENT && !k2); }
    /* Large buffers are staged and released; one the host pool cannot hold
     * (this model's arena is 64 KiB) is answered STATUS_INSUFFICIENT_RESOURCES
     * without reaching the driver, the host kept. */
    static uint8_t large[NDIS_NT_CONTROL_BUFFER];large[0]=0x41;
    { const unsigned before_ioctls=r31_ioctls;
      assert(r31_ioctl(k,7,buffered,large,sizeof(large),out,2,&io)==0 && io.status==0xc000009au && r31_ioctls==before_ioctls && ndis_host_live(&h)); }
    assert(r31_ioctl(k,7,buffered,large,60000,out,2,&io)==0 && !io.status && out[0]==0x42 && ndis_host_live(&h));
    assert(r31_ioctl(k,7,neither,large,60000,out,4,&io)==0 && !io.status && io.written==4);
    /* A driver that fails the create: no handle, the open released. */
    r31_fail_create=true;
    { uint32_t k2,s2;assert(r31_open("Passthru",0x80000000u,7,&k2,&s2)==0 && !k2 && s2==0xc0000022u); }
    r31_fail_create=false;
    assert(ndis_nt_control_opens(&services,0)==1 && r31_word(device+4)==1);
    /* A second open; deregistration with opens: the link goes at once, the
     * device at the last close; the open handles keep working. */
    uint32_t k3;assert(r31_open("Passthru",0,9,&k3,&status)==0 && k3 && k3!=k && r31_word(device+4)==2);
    assert(r31_close(k,7)==0 && r31_cleanups==1 && r31_closes==1 && r31_word(device+4)==1);
    assert(r31_close(k,7)==-EBADF);
    dh[0]=handle;assert(svc(NDIS_OP_NdisMDeregisterDevice,dh,1)==NDIS_SUCCESS);
    assert(ndis_nt_control_find(&services,"Passthru")<0 && services.control[0].live && services.control[0].deleted);
    { uint32_t k2,s2;assert(r31_open("Passthru",0,7,&k2,&s2)==-ENOENT); }
    assert(r31_ioctl(k3,9,buffered,in,2,out,2,&io)==0 && !io.status && r31_live_devices()==before+1);
    /* The owner exits: its handle is orphaned, then closed by the worker;
     * the device and its record go with the last close. */
    assert(ndis_control_process_exit(&r31_table,&r31_env,9)==1 && r31_ioctl(k3,9,buffered,in,2,out,2,&io)==-EBADF);
    { uint64_t due;unsigned passes=0;while(ndis_control_service(&r31_table,&r31_env,&due) && passes<8) passes++;assert(passes<8); }
    assert(r31_cleanups==2 && r31_closes==2);
    assert(r31_live_devices()==before && !services.control[0].live && r31_word(mp.driver_object+4)!=device);
    /* A protocol / IM component's DriverEntry (round 30's component wrapper):
     * the device belongs to the component's own DRIVER_OBJECT; after
     * NdisTerminateWrapper the wrapper names no driver. */
    ns.component_count=1;ns.component_entry=1;ns.component[0].driver=r23_driver();
    { uint32_t buf=ndis_nt_pool(&r,0,8,1),w[4]={buf,0x20d000,0x20d100,0};assert(buf && !svc(NDIS_OP_NdisInitializeWrapper,w,4));
      const uint32_t cw=r31_word(buf);assert(cw && cw==ns.component[0].wrapper);
      assert(r31_registered(cw,"\\Device\\IansCtl","\\GLOBAL??\\IansCtl",majors,&d2,&h2)==NDIS_SUCCESS);
      assert(r31_word(d2+8)==ns.component[0].driver && ndis_nt_control_find(&services,"ianSCTL")>=0);
      dh[0]=h2;assert(svc(NDIS_OP_NdisMDeregisterDevice,dh,1)==NDIS_SUCCESS && ndis_nt_control_find(&services,"IansCtl")<0);
      uint32_t tw[2]={cw,0};assert(!svc(NDIS_OP_NdisTerminateWrapper,tw,2));
      assert(r31_registered(cw,"\\Device\\IansCtl","\\DosDevices\\IansCtl",majors,&d2,&h2)==NDIS_NOT_SUPPORTED); }
    ns.component_entry=0;ns.component_count=0;memset(ns.component,0,sizeof(ns.component));
    assert(ndis_host_live(&h) && r31_stops==0);
    puts("PASS NDIS round 31 NdisMRegisterDevice: control device, OPEN/IOCTL (four methods)/CLOSE, refusals, deregistration with opens, exit closes");
}
static void round31_control_containment(void)
{
    uint32_t device,handle,k,status;struct ndis_control_io io;uint8_t in[4]={1,2,3,4},out[4];
    const uint32_t buffered=(0x12u<<16)|(0x801u<<2);
    /* A dispatch routine that never returns: the waiter's bound stops the host. */
    r31_setup();
    assert(r31_registered(mp.wrapper,"\\Device\\Hang","\\DosDevices\\Hang",r31_majors(false),&device,&handle)==NDIS_SUCCESS);
    assert(r31_open("Hang",0,7,&k,&status)==0 && k);
    r31_hang=true;const uint64_t start=r31_clock;
    assert(r31_ioctl(k,7,buffered,in,4,out,4,&io)==-EIO && r31_stops==1 && !strcmp(r31_why,"control-device-dispatch-hang"));
    assert(!ndis_host_live(&h) && r31_clock-start>=NDIS_CONTROL_CALL_US);
    /* The handle went with its host; a close needs no driver. */
    assert(r31_close(k,7)==-EBADF);
    /* Round 32 (lead decision 2): an IRP pended for longer than the old
     * 2 s bound is not a hang: the caller waits until the driver completes it. */
    r31_setup();
    assert(r31_registered(mp.wrapper,"\\Device\\Pend","\\DosDevices\\Pend",r31_majors(false),&device,&handle)==NDIS_SUCCESS);
    assert(r31_open("Pend",0,7,&k,&status)==0 && k);
    r31_pend=true;r31_late=r31_clock+5u*NDIS_CONTROL_CALL_US;
    assert(r31_ioctl(k,7,buffered,in,4,out,4,&io)==0 && !io.status && ndis_host_live(&h) && r31_stops==0 && r31_clock>=r31_late);
    r31_pend=false;
    /* A routine that returns a status without completing its IRP: a contained fault. */
    r31_setup();
    assert(r31_registered(mp.wrapper,"\\Device\\Lost","\\DosDevices\\Lost",r31_majors(false),&device,&handle)==NDIS_SUCCESS);
    assert(r31_open("Lost",0,7,&k,&status)==0 && k);
    r31_no_complete=true;
    assert(r31_ioctl(k,7,buffered,in,4,out,4,&io)==-EIO && !ndis_host_live(&h) && r31_stops==0);
    /* No IRP_MJ_CLEANUP entry: answered as NdisGenericIrpHandler does, the close still goes. */
    r31_setup();
    assert(r31_registered(mp.wrapper,"\\Device\\Plain","\\DosDevices\\Plain",r31_majors(false),&device,&handle)==NDIS_SUCCESS);
    assert(r31_open("Plain",0,7,&k,&status)==0 && k && r31_close(k,7)==0 && r31_cleanups==0 && r31_closes==1 && r31_word(device+4)==0);
    /* Every open slot of the host taken: the next create is answered
     * STATUS_INSUFFICIENT_RESOURCES without reaching the driver. */
    { uint32_t keys[NDIS_NT_CONTROL_OPENS];const unsigned creates=r31_creates;
      for(unsigned i=0;i<NDIS_NT_CONTROL_OPENS;i++) assert(r31_open("Plain",0,7,&keys[i],&status)==0 && keys[i] && !status);
      uint32_t extra;assert(r31_open("Plain",0,7,&extra,&status)==0 && !extra && status==0xc000009au && r31_creates==creates+NDIS_NT_CONTROL_OPENS);
      for(unsigned i=0;i<NDIS_NT_CONTROL_OPENS;i++) assert(r31_close(keys[i],7)==0);
      assert(r31_word(device+4)==0 && !ndis_nt_control_opens(&services,0)); }
    /* The host stops with an open handle: everything is host pool, released with it. */
    assert(r31_open("Plain",0,7,&k,&status)==0 && k);
    ndis_host_stop(&h,"test-stop",0,0,0);ndis_nt_services_stop(&services);
    assert(!services.control[0].live && !services.control_open[0].live);
    for(unsigned i=0;i<NDIS_NT_CONTROL_CALLS;i++) assert(!services.control_call[i].live);
    assert(r31_ioctl(k,7,buffered,in,4,out,4,&io)==-EIO && r31_close(k,7)==-EBADF);
    /* The table without services (rounds 1-30): the honest refusal. */
    r31_setup();ns.ops.register_device=0;ns.ops.deregister_device=0;device_refusals=0;
    assert(r31_registered(mp.wrapper,"\\Device\\X","\\DosDevices\\X",r31_majors(false),&device,&handle)==NDIS_NOT_SUPPORTED && device_refusals==1 && !device);
    puts("PASS NDIS round 31 control-device containment: dispatch hang, IRP pended past 2 s waited for, uncompleted return, NULL entry, host stop");
}
