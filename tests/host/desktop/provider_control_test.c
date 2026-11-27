/* Real toolkit, cp adapter and nw2 store. SPDX-License-Identifier: MIT */
#include "control.h"
#include "share.h"
#include "acc_test.h"
#include <unistd.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char config[1024];
static struct cp_provider_view result;
static int pending;
static int start(void *ctx,const struct cp_provider_request *in)
{
    (void)ctx;assert(!pending);struct cp_provider_request q=*in;
    cp_provider_run(config,&q,&result);pending=1;
    for(unsigned i=0;i<15;i++)assert(!q.password[i] && !q.old_password[i] && !q.confirm[i]);return 0;
}
static int poll_result(void *ctx,struct cp_provider_view *out)
{ (void)ctx;if(!pending)return 0;*out=result;pending=0;return 1; }
static int account_start(void *ctx,const struct cpa_request *q) { (void)ctx;(void)q;return 0; }
static void ready(void) { cp_jobs_poll(&app);assert(!app.provider_busy); }
static void edit(int id,const char *s)
{
    for(;*s;s++) { struct du_event e={.type=DU_EV_KEY,.id=id,.ch=(unsigned char)*s};ui.event(&ui,&e,ui.user); }
}
static void frame(const char *path,const char *name) { du_render(&ui);at_save(path,name,&ui); }
int main(int argc,char **argv)
{
    assert(argc==2);assert(!setenv("NS_TEST_SECURITY",argv[1],1));snprintf(config,sizeof(config),"%s/sharing.cfg",argv[1]);
    struct ns_config c;ns_defaults(&c);c.files=1;
    c.shares[0]=(struct ns_share){.present=1,.access=NS_PASSWORD,.read_set=1,.full_set=1,.name="DATA",.path="/data"};
    assert(!ns_lm_hash("Read-Old",c.shares[0].read_hash));assert(!ns_lm_hash("Full-Old",c.shares[0].full_hash));assert(!ns_save(config,&c));
    app.host=(struct cp_host){.provider_begin=start,.provider_poll=poll_result,.accounts_begin=account_start};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_NETWORK));
    assert(du_get(&ui,CP_PROVIDER_OPEN) && !du_get(&ui,CP_PROVIDER_OPEN)->disabled);
    frame(argv[1],"cp-network-provider-entry");at_click_widget(&ui,CP_PROVIDER_OPEN);
    assert(app.provider_active);ready();
    frame(argv[1],"cp-network-services");
    assert(du_get(&ui,CP_PROVIDER_FILES)->value==1);at_click_widget(&ui,CP_PROVIDER_FILES);
    du_set_text(du_get(&ui,CP_PROVIDER_WINS1),"10.0.0.1");
    du_set_text(du_get(&ui,CP_PROVIDER_WINS2),"10.0.0.2");
    du_set_text(du_get(&ui,CP_PROVIDER_GROUP),"CIUKI-DOGS");
    at_click_widget(&ui,CP_PROVIDER_APPLY);ready();assert(!result.error && !ns_load(config,&c));
    assert(!c.files && c.wins[0]==0x0100000a && !strcmp(c.workgroup,"CIUKI-DOGS"));
    cp_open(&app,CP_PASSWORDS);app.accounts=(struct cpa_view){.valid=1,.self_uid=1000,.self_admin=1,.count=1,
        .records={{.uid=1000,.flags=CPA_ENABLED|CPA_ADMIN,.name="Owner"}}};
    app.account_uid=1000;app.account_loaded=1;app.account_busy=0;
    /* Rebuild from a real page event after the asynchronous account read. */
    du_post(&ui,DU_EV_ACTIVATE,CP_PROVIDER_OPEN,0);ready();
    assert(app.provider.count==2 && du_get(&ui,CP_PROVIDER_LIST));frame(argv[1],"cp-provider-passwords");
    edit(CP_PROVIDER_OLD,"wrong");edit(CP_PROVIDER_NEW,"Read-New");edit(CP_PROVIDER_CONFIRM,"Read-New");
    frame(argv[1],"cp-provider-masked");at_click_widget(&ui,CP_PROVIDER_APPLY);ready();assert(result.error==-EACCES);
    assert(!app.provider_request.password[0] && !app.provider_request.old_password[0]);
    edit(CP_PROVIDER_OLD,"Read-Old");edit(CP_PROVIDER_NEW,"Read-New");edit(CP_PROVIDER_CONFIRM,"Read-New");
    at_click_widget(&ui,CP_PROVIDER_APPLY);ready();assert(!result.error);frame(argv[1],"cp-provider-password-changed");
    edit(CP_PROVIDER_OLD,"erase me");at_click_widget(&ui,CP_PROVIDER_BACK);assert(!app.provider_active && !app.provider_request.old_password[0]);
    /* fx-gap61 (SS-2), fx-areafix-life2: the Passwords Properties sheet of an administrator with the
     * network service has the Remote Administration page (1660: the sheet's tabs). */
    assert(!du_get(&ui,CP_PROVIDER_REMOTE_OPEN) && du_get(&ui,CP_PROVIDER_OPEN) && !du_get(&ui,CP_PROVIDER_OPEN)->disabled);
    struct du_widget *tabs=du_get(&ui,1660);
    assert(tabs && tabs->count==3 && !strcmp(tabs->items[0].text[0],"Change Passwords") &&
           !strcmp(tabs->items[1].text[0],"Remote Administration") && !strcmp(tabs->items[2].text[0],"User Profiles"));
    frame(argv[1],"cp-passwords-sheet");
    du_post(&ui,DU_EV_SELECT,1660,2);assert(du_get(&ui,1659) && du_get(&ui,1667)->value && !app.provider_active);
    du_post(&ui,DU_EV_SELECT,1660,1);ready();
    assert(app.provider_active && app.provider_remote && du_get(&ui,CP_PROVIDER_REMOTE_ENABLE) && !du_get(&ui,CP_PROVIDER_LIST) &&
           !du_get(&ui,CP_PROVIDER_BACK));
    at_click_widget(&ui,CP_PROVIDER_REMOTE_ENABLE);edit(CP_PROVIDER_NEW,"Admin-1");edit(CP_PROVIDER_CONFIRM,"Admin-1");
    at_click_widget(&ui,CP_PROVIDER_APPLY);ready();assert(result.error==-ENOTCONN && strstr(app.provider_note,"file sharing"));
    assert(!app.provider_request.password[0] && !ns_load(config,&c) && ns_share_find(&c,"ADMIN$")<0);
    c.files=1;assert(!ns_save(config,&c));at_click_widget(&ui,CP_PROVIDER_REFRESH);ready();
    du_get(&ui,CP_PROVIDER_REMOTE_ENABLE)->value=1;edit(CP_PROVIDER_NEW,"Admin-1");edit(CP_PROVIDER_CONFIRM,"Admin-2");
    at_click_widget(&ui,CP_PROVIDER_APPLY);assert(!app.provider_busy && strstr(app.provider_note,"same password"));
    du_get(&ui,CP_PROVIDER_REMOTE_ENABLE)->value=1;edit(CP_PROVIDER_NEW,"Admin-1");edit(CP_PROVIDER_CONFIRM,"Admin-1");
    at_click_widget(&ui,CP_PROVIDER_APPLY);ready();assert(!result.error && result.remote_admin && du_get(&ui,CP_PROVIDER_REMOTE_ENABLE)->value);
    assert(!ns_load(config,&c) && ns_share_find(&c,"ADMIN$")>=0 && ns_share_find(&c,"C$")>=0);
    frame(argv[1],"cp-provider-remote-admin");
    du_get(&ui,CP_PROVIDER_REMOTE_ENABLE)->value=0;at_click_widget(&ui,CP_PROVIDER_APPLY);ready();
    assert(!result.error && !result.remote_admin && !ns_load(config,&c) && ns_share_find(&c,"ADMIN$")<0);
    edit(CP_PROVIDER_NEW,"erase on leave");du_post(&ui,DU_EV_SELECT,1660,0);
    assert(!app.provider_active && !du_get(&ui,CP_PROVIDER_REMOTE_ENABLE) && !app.provider_request.password[0] && du_get(&ui,1661));
    du_post(&ui,DU_EV_ACTIVATE,CP_PROVIDER_OPEN,0);ready();edit(CP_PROVIDER_NEW,"erase too");cp_open(&app,CP_NETWORK);
    assert(!app.provider_request.password[0] && !app.provider_active);
    cp_detach(&app);
    puts("PASS providers toolkit: actual service/WINS persistence, old-password refusal/change, masked input, completion, navigation erasure");
}
