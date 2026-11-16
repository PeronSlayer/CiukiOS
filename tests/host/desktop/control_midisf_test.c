/* Production panel and toolkit: both catalogue/confirmation orders.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "acc_test.h"
#include <errno.h>
static struct cp_app app;static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static struct cp_sf_request request;
static unsigned pending,completed,installs,install_attempts;
static int start_error;
static int setup_pending,setup_done,setup_error,setup_starts,administrator=1;
static int setup_begin(void *ctx,int action,const char *id)
{
    (void)ctx;assert(action==CP_COMPONENT_ADD && !strcmp(id,"soundfont"));
    if(!administrator)return -EPERM;
    assert(!setup_pending && !pending);setup_pending=1;setup_starts++;return 0;
}
static int setup_poll(void *ctx,struct cp_setup_result *result)
{
    (void)ctx;if(!setup_pending || !setup_done)return 0;setup_pending=setup_done=0;
    *result=(struct cp_setup_result){.action=CP_COMPONENT_ADD,.error=setup_error};return 1;
}
static void activate(unsigned id)
{struct du_event event={.type=DU_EV_ACTIVATE,.id=(int)id};ui.event(&ui,&event,ui.user);}
static int begin(void *ctx,const struct cp_sf_request *q)
{
    (void)ctx;assert(!pending);
    if(q->action==CP_SF_INSTALL){install_attempts++;if(start_error)return -EIO;}
    request=*q;pending=1;
    if(q->action==CP_SF_INSTALL){assert(!q->system && !strcmp(q->path,"/Documents/My bank.sf2"));installs++;}
    return 0;
}
static int poll_result(void *ctx,struct cp_sf_view *view)
{
    (void)ctx;if(!pending || !completed)return 0;pending=completed=0;
    *view=(struct cp_sf_view){.admin=1,.options={.gain=70,.reverb=1}};return 1;
}
static void confirm(int choice)
{
    /* Match the toolkit's event order: close the modal, then deliver result. */
    du_dialog_close(&ui);du_post(&ui,DU_EV_DIALOG,CP_SF_CONFIRM,choice);
}
static void open_install(void)
{
    cp_soundfont_install(&app,"/Documents/My bank.sf2");
    assert(pending && request.action==CP_SF_CATALOG && app.sf_busy && du_dialog_id(&ui)==CP_SF_CONFIRM);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    app.host=(struct cp_host){.sf_begin=begin,.sf_poll=poll_result,.setup_begin=setup_begin,.setup_poll=setup_poll};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;
    assert(!cp_attach(&app,&ui,CP_MULTIMEDIA));
    open_install();completed=1;cp_jobs_poll(&app);
    assert(du_dialog_id(&ui)==CP_SF_CONFIRM && pending && app.sf_busy && !installs);
    confirm(0);cp_jobs_poll(&app);assert(installs==1 && pending && request.action==CP_SF_INSTALL);
    completed=1;cp_jobs_poll(&app);assert(!app.sf_busy && !pending);
    open_install();confirm(0);cp_jobs_poll(&app);
    assert(installs==1 && pending && request.action==CP_SF_CATALOG);
    assert(app.sf_pending[0]);completed=1;cp_jobs_poll(&app);
    assert(installs==2 && pending && request.action==CP_SF_INSTALL);
    completed=1;cp_jobs_poll(&app);assert(!pending && !app.sf_pending[0] && !app.sf_busy);
    /* Cancel is final even if the catalogue completes afterwards. */
    open_install();confirm(1);completed=1;cp_jobs_poll(&app);
    assert(installs==2 && !pending && !app.sf_pending[0] && !du_dialog_id(&ui));
    open_install();start_error=1;confirm(0);completed=1;cp_jobs_poll(&app);
    assert(installs==2 && install_attempts==3 && !app.sf_busy && app.sf_pending[0]);
    assert(strstr(du_get(&ui,3)->text,"could not start"));
    cp_jobs_poll(&app);assert(install_attempts==3); /* no UI retry loop */
    start_error=0;app.sf_pending[0]=0;
    assert(du_get(&ui,CP_SF_ADD) && du_get(&ui,CP_SF_FULL));
    struct du_widget *button=du_get(&ui,CP_SF_FULL);
    assert(button->box.x==24 && button->box.w==508 && !button->disabled);
    assert(du_label_width("Installa il banco General MIDI completo dal CD")<button->box.w-24);
    app.sf.admin=0;activate(CP_SF_FULL);assert(!setup_pending && !setup_starts);
    app.sf.admin=1;administrator=0;activate(CP_SF_FULL);assert(!app.setup_busy && !setup_pending);
    administrator=1;setup_error=CP_COMPONENT_NO_CD;
    activate(CP_SF_FULL);assert(setup_pending && app.setup_busy && app.sf_component);
    assert(du_get(&ui,CP_SF_FULL)->disabled && du_get(&ui,CP_SF_ADD)->disabled);
    setup_done=1;cp_jobs_poll(&app);assert(du_dialog_id(&ui)==CP_SF_FULL_CD && !app.setup_busy);
    setup_error=CP_COMPONENT_WRONG_CD;du_dialog_close(&ui);du_post(&ui,DU_EV_DIALOG,CP_SF_FULL_CD,0);
    assert(setup_pending);setup_done=1;cp_jobs_poll(&app);assert(du_dialog_id(&ui)==CP_SF_FULL_CD);
    assert(strstr(ui.dialog.text,"another build"));
    du_dialog_close(&ui);du_post(&ui,DU_EV_DIALOG,CP_SF_FULL_CD,1);assert(!app.sf_component && !setup_pending);
    setup_error=0;activate(CP_SF_FULL);setup_done=1;cp_jobs_poll(&app);
    assert(!app.sf_component && pending && request.action==CP_SF_CATALOG);
    assert(strstr(du_get(&ui,3)->text,"Full General MIDI bank installed"));
    completed=1;cp_jobs_poll(&app);assert(!pending && installs==2);
    setup_error=-ENOSPC;activate(CP_SF_FULL);setup_done=1;cp_jobs_poll(&app);
    assert(strstr(du_get(&ui,3)->text,"Not enough disk space"));completed=1;cp_jobs_poll(&app);
    assert(app.sf.options.gain==70 && app.sf.options.reverb && !app.sf.options.path[0]);
    puts("PASS full bank: administrator gate, async component job, no/wrong CD retry/cancel, catalogue refresh, ENOSPC, unchanged MIDI preferences and Add SoundFont");
    cp_detach(&app);du_release(&ui);
    puts("PASS SoundFont real confirmation: catalogue first, confirm first, exactly one user install, cancel, reported start error without retry loop");
    return 0;
}
