/* fx-ndis round 13: SetupDiCallClassInstaller's co-installer sequence
 * (apps/ndhelper/dif.c) against scripted co-installers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/ndhelper/dif.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct script {
    uint32_t pre[DIF_HELPERS], post[DIF_HELPERS], handler;
    char log[512]; unsigned at;
    uint32_t seen_result[DIF_HELPERS]; uint32_t seen_private[DIF_HELPERS];
    uint32_t fail_dif;            /* a code whose pre-processing fails at helper 0 */
};
static unsigned checks;
static void note(struct script *s,const char *text)
{ size_t n=strlen(text);assert(s->at+n<sizeof(s->log));memcpy(s->log+s->at,text,n+1);s->at+=(unsigned)n; }
static uint32_t call(void *ctx,unsigned i,uint32_t dif,struct dif_context *c)
{
    struct script *s=ctx;char text[32];
    snprintf(text,sizeof(text),"%c%u:%x ",c->post?'+':'-',i,dif);note(s,text);
    if(!c->post) { assert(!c->result && !c->private_data);c->private_data=0x1000u+i;
                   return dif==s->fail_dif && !i?5u:s->pre[i]; }
    s->seen_result[i]=c->result;s->seen_private[i]=c->private_data;return s->post[i];
}
static uint32_t handler(void *ctx,uint32_t dif)
{ struct script *s=ctx;char text[16];snprintf(text,sizeof(text),"H:%x ",dif);note(s,text);return s->handler; }
static void reset(struct script *s,struct dif_ops *o,unsigned count)
{ memset(s,0,sizeof(*s));*o=(struct dif_ops){.ctx=s,.count=count,.call=call,.handler=handler}; }
static void single(void)
{
    struct script s;struct dif_ops o;struct dif_trace t;
    /* Pre in order, default handler, post in reverse, InstallResult passed. */
    reset(&s,&o,3);s.pre[0]=ERROR_DI_POSTPROCESSING_REQUIRED;s.pre[2]=ERROR_DI_POSTPROCESSING_REQUIRED;
    s.post[2]=0;s.post[0]=0;
    assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==0);
    assert(!strcmp(s.log,"-0:2 -1:2 -2:2 H:2 +2:2 +0:2 "));
    assert(t.calls==3 && t.post_calls==2 && t.handled && t.failed_at==-1);
    assert(s.seen_private[0]==0x1000 && s.seen_private[2]==0x1002);checks++;
    /* The handler's error reaches post-processing; a post-processor may
     * replace the status, which the next one sees. */
    reset(&s,&o,2);s.pre[0]=s.pre[1]=ERROR_DI_POSTPROCESSING_REQUIRED;s.handler=1117;s.post[1]=0;s.post[0]=0;
    assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==0 && s.seen_result[1]==1117 && s.seen_result[0]==0);checks++;
    reset(&s,&o,2);s.pre[0]=s.pre[1]=ERROR_DI_POSTPROCESSING_REQUIRED;s.post[1]=31;s.post[0]=31;
    assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==31 && s.seen_result[0]==31);checks++;
    /* A pre-processing error stops the chain and the default handler, but
     * earlier co-installers that asked still post-process. */
    reset(&s,&o,3);s.pre[0]=ERROR_DI_POSTPROCESSING_REQUIRED;s.pre[1]=1450;s.post[0]=1450;
    assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==1450);
    assert(!strcmp(s.log,"-0:2 -1:2 +0:2 ") && !t.handled && t.failed_at==1 && s.seen_result[0]==1450);checks++;
    /* ERROR_DI_DO_DEFAULT is not a co-installer status. */
    reset(&s,&o,2);s.pre[0]=ERROR_DI_DO_DEFAULT;
    assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==ERROR_DI_DO_DEFAULT && !t.handled && t.calls==1);checks++;
    /* Codes device co-installers never receive: only the handler runs. */
    const uint32_t class_only[]={DIF_REGISTER_COINSTALLERS,DIF_ALLOW_INSTALL,DIF_INSTALLDEVICEFILES,DIF_SELECTBESTCOMPATDRV};
    for(unsigned i=0;i<4;i++) {
        reset(&s,&o,2);assert(!dif_device_coinstallers(class_only[i]));
        assert(dif_run(&o,class_only[i],&t)==0 && !t.calls && t.handled);checks++;
    }
    assert(dif_device_coinstallers(DIF_INSTALLINTERFACES) && dif_device_coinstallers(DIF_REMOVE) &&
           dif_device_coinstallers(DIF_NEWDEVICEWIZARD_FINISHINSTALL) && dif_device_coinstallers(DIF_DESTROYPRIVATEDATA));
    /* No handler ("None"): co-installers only. */
    reset(&s,&o,1);o.handler=NULL;assert(dif_run(&o,DIF_NEWDEVICEWIZARD_FINISHINSTALL,&t)==0 && !t.handled && t.calls==1);checks++;
    /* Bounds: more than DIF_HELPERS, or helpers without a call. */
    reset(&s,&o,DIF_HELPERS+1);assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==ERROR_INVALID_COINSTALLER && !t.calls);
    reset(&s,&o,1);o.call=NULL;assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==ERROR_INVALID_COINSTALLER);
    assert(dif_run(NULL,DIF_INSTALLDEVICE,NULL)==ERROR_INVALID_COINSTALLER);checks+=3;
    /* Zero co-installers: the handler alone. */
    reset(&s,&o,0);s.handler=87;assert(dif_run(&o,DIF_INSTALLDEVICE,&t)==87 && t.handled);checks++;
}
static void sequences(void)
{
    struct script s;struct dif_ops o;struct dif_trace t[DIF_SEQUENCE];unsigned ran;
    reset(&s,&o,1);
    assert(dif_run_sequence(&o,0,t,&ran)==0 && ran==5);
    assert(!strcmp(s.log,"H:22 -0:20 H:20 -0:2 H:2 -0:1e H:1e -0:c H:c "));checks++;
    /* A failed INSTALLDEVICE ends it before FINISHINSTALL; private data is
     * still released. */
    reset(&s,&o,1);s.fail_dif=DIF_INSTALLDEVICE;
    assert(dif_run_sequence(&o,0,t,&ran)==5 && ran==4);
    assert(!strcmp(s.log,"H:22 -0:20 H:20 -0:2 -0:c H:c "));checks++;
    /* A failed FINISHINSTALL is recorded, not the outcome. */
    reset(&s,&o,1);s.fail_dif=DIF_NEWDEVICEWIZARD_FINISHINSTALL;
    assert(dif_run_sequence(&o,0,t,&ran)==0 && ran==5 && t[3].result==5);checks++;
    /* A failed default handler for co-installer registration stops early;
     * no co-installer was registered, so none sees the private-data release. */
    reset(&s,&o,1);s.handler=8;
    assert(dif_run_sequence(&o,0,t,&ran)==8 && ran==2 && t[1].calls==0 && t[1].handled);
    assert(!strcmp(s.log,"H:22 H:c "));checks++;
    /* Removal. */
    reset(&s,&o,2);s.pre[1]=ERROR_DI_POSTPROCESSING_REQUIRED;
    assert(dif_run_sequence(&o,1,t,&ran)==0 && ran==2);
    assert(!strcmp(s.log,"-0:5 -1:5 H:5 +1:5 -0:c -1:c H:c +1:c "));checks++;
    const uint32_t *codes;assert(dif_sequence(0,&codes)==5 && codes[0]==DIF_REGISTER_COINSTALLERS && codes[4]==DIF_DESTROYPRIVATEDATA);
    assert(dif_sequence(1,&codes)==2 && codes[0]==DIF_REMOVE);checks++;
}
/* fx-ndis round 14 (lead decision 8): a co-installer written by DDInstall's
 * AddReg joins after DIF_INSTALLDEVICE; one the AddReg list replaced leaves. */
static void phases(void)
{
    struct script s;struct dif_ops o;struct dif_trace t[DIF_SEQUENCE];unsigned ran;
    static const uint32_t both[]={DIF_HELPER_REGISTERED|DIF_HELPER_INSTALLED,DIF_HELPER_INSTALLED,DIF_HELPER_REGISTERED};
    reset(&s,&o,3);o.phases=both;
    assert(dif_run_sequence(&o,0,t,&ran)==0 && ran==5);
    assert(!strcmp(s.log,"H:22 -0:20 -2:20 H:20 -0:2 -2:2 H:2 -0:1e -1:1e H:1e -0:c -1:c H:c "));checks++;
    /* A failed DIF_INSTALLDEVICE never wrote the AddReg list. */
    reset(&s,&o,3);o.phases=both;s.handler=0;s.fail_dif=DIF_INSTALLDEVICE;
    assert(dif_run_sequence(&o,0,t,&ran)==5 && ran==4);
    assert(!strcmp(s.log,"H:22 -0:20 -2:20 H:20 -0:2 -0:c -2:c H:c "));checks++;
    /* Removal: the installed list (DDInstall's AddReg result). */
    reset(&s,&o,3);o.phases=both;
    assert(dif_run_sequence(&o,1,t,&ran)==0 && ran==2 && !strcmp(s.log,"-0:5 -1:5 H:5 -0:c -1:c H:c "));checks++;
    /* Post-processing in reverse among the co-installers called. */
    reset(&s,&o,3);o.phases=both;s.pre[0]=s.pre[1]=ERROR_DI_POSTPROCESSING_REQUIRED;
    assert(dif_run_mask(&o,DIF_NEWDEVICEWIZARD_FINISHINSTALL,DIF_HELPER_INSTALLED,&t[0])==0 && t[0].calls==2 && t[0].post_calls==2);
    assert(!strcmp(s.log,"-0:1e -1:1e H:1e +1:1e +0:1e "));checks++;
}
int main(void)
{
    single();sequences();phases();
    printf("PASS fx-ndis round 13 DIF sequence checks=%u\n",checks);
    return 0;
}
