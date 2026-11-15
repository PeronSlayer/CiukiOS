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
    app.host=(struct cp_host){.sf_begin=begin,.sf_poll=poll_result};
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
    cp_detach(&app);du_release(&ui);
    puts("PASS SoundFont real confirmation: catalogue first, confirm first, exactly one user install, cancel, reported start error without retry loop");
    return 0;
}
