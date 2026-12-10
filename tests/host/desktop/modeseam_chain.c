/* Real desktop session/presenter, linked to the isolated production kernel. */
#define main modeseam_desktop_unused_main
#include "v3_test.c"
extern void modeseam_kernel_init(void),modeseam_kernel_fault(unsigned),modeseam_kernel_check(unsigned),modeseam_kernel_finish(void);
extern uint32_t modeseam_kernel_call(void *,uint32_t);
uint32_t desk_w32_record(void *record,uint32_t bytes)
{ return modeseam_kernel_call(record,bytes); }
int ciuki_win32_presenter_lease(struct desktop *,uint32_t,int,int,uint32_t,uint32_t,uint32_t,uint32_t);
static int chain_root,chain_window;
static int chain_lease(struct desktop *dd,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t generation)
{
    int mode=w==1024 ? 0x117 : 0x111;
    if(acquire){dd->v3_lease_tuple.native_width=w;dd->v3_lease_tuple.native_height=h;dd->v3_lease_tuple.native_bpp=bpp;}
    return ciuki_win32_presenter_lease(dd,pid,acquire,mode,w,h,bpp,generation);
}
void modeseam_chain_init(void)
{
    setup();modeseam_kernel_init();d.time_ns=NULL;d.now_ns=1000000000ull;
    chain_root=peer(10,42);
    chain_window=create(chain_root,20,1,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0);
    desk_focus(&d,chain_window);flush();d.v3_lease=chain_lease;
}
int modeseam_chain_request(unsigned flags,unsigned w,unsigned h,unsigned bpp,uint32_t *words)
{
    struct ciuki_message request;msg(&request,DESK_V3_LEASE,16,1,1);
    desk_put32(request.data+16,flags);desk_put32(request.data+20,w);desk_put32(request.data+24,h);desk_put32(request.data+28,bpp);
    unsigned before=fake_sent;
    int error=desk_v3_receive(&d,chain_root,&request);flush();
    memset(words,0,18*sizeof(*words));
    for(unsigned i=before;i<fake_sent;i++)if(fake_messages[i].data[1]==DESK_V3_LEASE_EVENT)
        for(unsigned j=0;j<18;j++)words[j]=desk_get32(fake_messages[i].data+16+4*j);
    if(error){
        modeseam_kernel_check(1);
        assert(d.v3_lease_state==1 && d.v3_lease_tuple.generation && d.v3_lease_tuple.mode==0x117);
        assert(d.v3_lease_w==1024 && d.v3_lease_h==768);
    }
    return error;
}
void modeseam_chain_fault(unsigned fault){modeseam_kernel_fault(fault);}
void modeseam_chain_finish(void)
{
    modeseam_kernel_fault(0);desk_v3_revoke(&d);flush();modeseam_kernel_check(0);
    cleanup();modeseam_kernel_finish();
}
