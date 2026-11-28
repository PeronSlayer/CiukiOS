/* fx-ndis round 13: one DIF request over the device co-installers (dif.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dif.h"
int dif_device_coinstallers(uint32_t dif)
{
    return dif!=DIF_ALLOW_INSTALL && dif!=DIF_INSTALLDEVICEFILES && dif!=DIF_SELECTBESTCOMPATDRV &&
           dif!=DIF_REGISTER_COINSTALLERS;
}
uint32_t dif_run(const struct dif_ops *ops, uint32_t dif, struct dif_trace *t)
{ return dif_run_mask(ops,dif,DIF_HELPER_REGISTERED|DIF_HELPER_INSTALLED,t); }
uint32_t dif_run_mask(const struct dif_ops *ops, uint32_t dif, uint32_t mask, struct dif_trace *t)
{
    struct dif_context context[DIF_HELPERS];
    int post[DIF_HELPERS];
    struct dif_trace local;
    if(!t) t=&local;
    for(unsigned i=0;i<sizeof(*t);i++) ((volatile uint8_t *)t)[i]=0;
    t->failed_at=-1;
    if(!ops || ops->count>DIF_HELPERS || (ops->count && !ops->call)) { t->result=ERROR_INVALID_COINSTALLER;return t->result; }
    unsigned count=dif_device_coinstallers(dif)?ops->count:0;
    uint32_t status=DIF_NO_ERROR;
    for(unsigned i=0;i<DIF_HELPERS;i++) { post[i]=0;context[i].post=0;context[i].result=0;context[i].private_data=0; }
    for(unsigned i=0;i<count;i++) {
        if(ops->phases && !(ops->phases[i]&mask)) continue;   /* not in CoInstallers32 for this request */
        uint32_t r=ops->call(ops->ctx,i,dif,&context[i]);t->calls++;t->pre[i]=r;
        if(r==ERROR_DI_POSTPROCESSING_REQUIRED) { post[i]=1;continue; }
        if(r==DIF_NO_ERROR) continue;
        status=r;t->failed_at=(int)i;break;
    }
    if(status==DIF_NO_ERROR && ops->handler) { status=ops->handler(ops->ctx,dif);t->handled=1; }
    for(unsigned k=count;k-->0;) if(post[k]) {
        /* The same record: PrivateData is the co-installer's own pointer
         * from its pre-processing call ("Co-installer Interface"). */
        context[k].post=1;context[k].result=status;
        status=ops->call(ops->ctx,k,dif,&context[k]);t->post_calls++;
    }
    t->result=status;return status;
}
static const uint32_t install_codes[]={DIF_REGISTER_COINSTALLERS,DIF_INSTALLINTERFACES,DIF_INSTALLDEVICE,
                                      DIF_NEWDEVICEWIZARD_FINISHINSTALL,DIF_DESTROYPRIVATEDATA};
static const uint32_t remove_codes[]={DIF_REMOVE,DIF_DESTROYPRIVATEDATA};
unsigned dif_sequence(int removal,const uint32_t **codes)
{
    *codes=removal?remove_codes:install_codes;
    return removal?2u:5u;
}
uint32_t dif_run_sequence(const struct dif_ops *ops,int removal,struct dif_trace *traces,unsigned *ran)
{
    const uint32_t *codes;unsigned n=dif_sequence(removal,&codes),done=0;uint32_t result=DIF_NO_ERROR;
    /* Without a successful DIF_REGISTER_COINSTALLERS no device co-installer
     * is registered (CoInstallers32 is its default handler's value), so the
     * later requests reach none of them. */
    struct dif_ops none;none.ctx=ops?ops->ctx:0;none.count=0;none.call=ops?ops->call:0;none.handler=ops?ops->handler:0;
    none.phases=0;
    int registered=removal,installed=removal;
    for(unsigned i=0;i<n;i++) {
        uint32_t code=codes[i];
        /* After a failed request only the private-data release remains. */
        if(result!=DIF_NO_ERROR && code!=DIF_DESTROYPRIVATEDATA) continue;
        uint32_t mask=installed?DIF_HELPER_INSTALLED:DIF_HELPER_REGISTERED;
        uint32_t r=dif_run_mask(!ops || registered || code==DIF_REGISTER_COINSTALLERS?ops:&none,code,mask,&traces[done++]);
        if(code==DIF_REGISTER_COINSTALLERS && r==DIF_NO_ERROR) registered=1;
        if(code==DIF_INSTALLDEVICE && r==DIF_NO_ERROR) installed=1;
        if(code==DIF_REGISTER_COINSTALLERS || code==DIF_INSTALLINTERFACES || code==DIF_INSTALLDEVICE || code==DIF_REMOVE)
            if(result==DIF_NO_ERROR) result=r;
    }
    *ran=done;return result;
}
