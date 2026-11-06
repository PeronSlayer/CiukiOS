/* SPDX-License-Identifier: MIT; production toolkit with async disk worker. */
#include "../../../apps/netshare/ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static struct du_ui ui;static struct ns_ui app;
static uint32_t pixels[640*500],previous[640*500];
static void wait_job(void)
{
    for (unsigned i=0;app.job.started && i<10000;i++) { ns_ui_idle(&app);struct timespec t={0,1000000};nanosleep(&t,NULL); }
    assert(!app.job.started);
}
static void event(int id,enum du_event_type type,int index)
{ ns_ui_event(&ui,&(struct du_event){.id=id,.type=type,.index=index},&app); }
static void frame(const char *dir,const char *name)
{
    du_render(&ui);memcpy(previous,pixels,sizeof(pixels));ui.dirty=1;du_render(&ui);assert(!memcmp(previous,pixels,sizeof(pixels)));
    char path[1024];snprintf(path,sizeof(path),"%s/%s.xrgb",dir,name);FILE *f=fopen(path,"wb");assert(f);assert(fwrite(pixels,4,640*500,f)==640*500);assert(!fclose(f));
    for (unsigned i=0;i<ui.count;i++) for (unsigned j=i+1;j<ui.count;j++) assert(ui.widgets[i].id!=ui.widgets[j].id);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==3);assert(!setenv("NS_TEST_SECURITY",argv[1],1));char path[1024],cache[1024];snprintf(path,sizeof(path),"%s/config",argv[1]);snprintf(cache,sizeof(cache),"%s/cache",argv[1]);
    assert(!cp_init(NULL));du_init(&ui,pixels,640,500);ui.focused_window=1;ns_ui_setup(&app,&ui,path,cache);wait_job();assert(app.loaded && !app.error);
    frame(argv[2],"sharing-identification");du_set_text(du_get(&ui,S_WINS1),"300.1.2.3");event(S_APPLY,DU_EV_ACTIVATE,0);assert(!app.job.started && !app.config.wins[0]);du_set_text(du_get(&ui,S_WINS1),"10.0.0.1");du_set_text(du_get(&ui,S_WINS2),"10.0.0.2");du_get(&ui,S_FILES)->value=1;event(S_APPLY,DU_EV_ACTIVATE,0);wait_job();assert(!app.error && app.config.files && app.config.wins[0] && app.config.wins[1]);
    event(S_TABS,DU_EV_SELECT,1);event(S_NEW,DU_EV_ACTIVATE,0);assert(app.editing);
    du_set_text(du_get(&ui,S_NAME),"Games");du_set_text(du_get(&ui,S_PATH),"/Documents/Games");
    du_combo_set(du_get(&ui,S_ACCESS),app.modes,3,NS_PASSWORD);
    ns_ui_event(&ui,&(struct du_event){.id=S_READ_PASS,.type=DU_EV_KEY,.ch='r'},&app);
    ns_ui_event(&ui,&(struct du_event){.id=S_FULL_PASS,.type=DU_EV_KEY,.ch='w'},&app);
    assert(!strcmp(app.read_password,"r") && !strcmp(app.full_password,"w"));
    assert(!du_get(&ui,S_READ_PASS)->text[0]);frame(argv[2],"sharing-passwords");event(S_SAVE,DU_EV_ACTIVATE,0);wait_job();
    assert(!app.error && app.config.shares[0].present && app.config.shares[0].access==NS_PASSWORD && app.config.shares[0].read_set && app.config.shares[0].full_set && !app.read_password[0]);
    frame(argv[2],"sharing-resources");
    event(S_SAVE,DU_EV_ACTIVATE,0);du_combo_set(du_get(&ui,S_TYPE),app.types,2,NS_PRINTER);event(S_TYPE,DU_EV_SELECT,NS_PRINTER);assert(du_get(&ui,S_PATH)->disabled && !du_get(&ui,S_PRINTER)->disabled);frame(argv[2],"sharing-printer");event(S_BACK,DU_EV_ACTIVATE,0);
    event(S_TABS,DU_EV_SELECT,2);frame(argv[2],"sharing-neighborhood-empty");
    app.browser.peers[0]=(struct ns_peer){.name="CIUKI-PC",.comment="Games and printers"};event(S_TABS,DU_EV_SELECT,2);assert(du_get(&ui,S_PEERS)->count==1);frame(argv[2],"sharing-neighborhood");
    app.browser.groups[0]=(struct ns_peer){.name="RETRO",.comment="MASTER"};event(S_ENTIRE,DU_EV_ACTIVATE,0);assert(du_get(&ui,S_PEERS)->count==1);frame(argv[2],"sharing-entire-network");event(S_OPEN,DU_EV_ACTIVATE,0);wait_job();assert(!app.error && !app.entire && !strcmp(app.requested,"RETRO"));
    char request[1040];snprintf(request,sizeof(request),"%s.request",cache);FILE *r=fopen(request,"rb");char group[16]={0};assert(r && fread(group,1,16,r)==16 && !strcmp(group,"RETRO"));fclose(r);
    event(S_TABS,DU_EV_SELECT,1);event(S_REMOVE,DU_EV_ACTIVATE,0);wait_job();assert(!app.error && !app.config.shares[0].present);
    ns_ui_destroy(&app);du_dialog_close(&ui);puts("PASS real toolkit Sharing: asynchronous load/save, identity/services, folder/printer editor, masked passwords, removal, WINS validation, Entire Network selection, seven retained/full frame comparisons");return 0;
}
