/* Browser main-thread dialog owner; the modem/phonebook run on a worker. */
#include "autodial.h"
#include "net.h"
#include <ciuki/net.h>
enum { DIAL_PROMPT=19000,DIAL_PASSWORD,DIAL_PROGRESS };
static struct ciuki_autodial *automatic_call;
static int automatic_choice,automatic_prompt;
const char *ciuki_chrome_cache_profile(void)
{
    static char path[600];if(!profile_ready)return NULL;
    if(browser_internet.cache_folder[0])return browser_internet.cache_folder;
    int n=snprintf(path,sizeof(path),"%s/Temporary Internet Files",profile_path);
    return n<0 || (size_t)n>=sizeof(path)?NULL:path;
}
static int automatic_control(unsigned op,struct ciuki_dialup *r)
{
#ifdef CIUKI_HOST
    (void)op;(void)r;return -ENOSYS;
#else
    return ciuki_dialup_control(op,r)?-errno:0;
#endif
}
int ciuki_chrome_network_gate(void)
{
    if(browser_internet.work_offline || automatic_choice==-2)return -2;
    if(automatic_choice<0)return -1;
    if(automatic_call) {
        int result=ciuki_autodial_poll(automatic_call);if(!result)return 0;
        ciuki_autodial_release(automatic_call);automatic_call=NULL;
        if(ui.dialog.id==DIAL_PROGRESS)du_dialog_close(&ui);
        automatic_prompt=0;
        if(result<0) {automatic_choice=-1;ciuki_chrome_status(_("The Dial-Up Networking connection failed or was cancelled."));return -1;}
        automatic_choice=1;return 1;
    }
    if(automatic_choice==1) {
        for(unsigned slot=0;slot<2;slot++) {
            struct ciuki_dialup live={.version=1,.size=sizeof(live),.flags=slot?CIUKI_DUN_VPN:0};
            if(!automatic_control(CIUKI_DUN_GET,&live) && live.state==CIUKI_DUN_CONNECTED)return 1;
        }
        automatic_choice=0;
    }
    if(!browser_internet.auto_dial)return 1;
    const char *state=ciuki_net_state_word();
    if(!strcmp(state,"address") || !strcmp(state,"dns-ok") || !strcmp(state,"dns-failed"))return 1;
    if(!automatic_prompt && active && !ui.dialog.kind) {
        const char *buttons[]={_("Connect"),_("Work Offline"),_("Cancel")};
        if(!du_message(&ui,DIAL_PROMPT,_("Dial-Up Connection"),browser_internet.dial_entry,DU_DLG_ICON_QUESTION,buttons,3,0,2))automatic_prompt=1;
    }
    return 0;
}
static int automatic_event(struct du_ui *u,const struct du_event *e)
{
    if(e->type!=DU_EV_DIALOG || (e->id!=DIAL_PROMPT && e->id!=DIAL_PASSWORD && e->id!=DIAL_PROGRESS))return 0;
    char password[128]={0};
    if(e->id==DIAL_PASSWORD && e->index==0 && e->text && strlen(e->text)<sizeof(password))strcpy(password,e->text);
    memset(u->dialog.text,0,sizeof(u->dialog.text));du_dialog_close(u);
    if(e->id==DIAL_PROMPT && e->index==0) {
        du_input_box(u,DIAL_PASSWORD,_("Dial-Up Connection"),_("Password for the selected Dial-Up connection:"),"");
        if(u->dialog.count>2)u->dialog.items[2].secret=1;
    }
    else if(e->id==DIAL_PASSWORD && e->index==0) {
        char path[600];const char *directory=profile_data(path,sizeof(path),"DialUp",1);
        automatic_call=ciuki_autodial_start(directory,browser_internet.dial_entry,password,automatic_control);
        if(!automatic_call) {automatic_choice=-1;automatic_prompt=0;}
        else {const char *buttons[]={_("Cancel"),_("Work Offline")};du_message(u,DIAL_PROGRESS,_("Dial-Up Connection"),_("Connecting..."),DU_DLG_ICON_INFO,buttons,2,0,0);}
    } else {
        automatic_choice=(e->id==DIAL_PROMPT && e->index==1)||(e->id==DIAL_PROGRESS && e->index==1)?-2:-1;
        if(automatic_choice==-2)browser_internet.work_offline=1;
        ciuki_autodial_cancel(automatic_call);ciuki_autodial_release(automatic_call);automatic_call=NULL;automatic_prompt=0;
    }
    volatile unsigned char *p=(void *)password;for(size_t i=0;i<sizeof(password);i++)p[i]=0;
    return 1;
}
