/* SPDX-License-Identifier: MIT */
#include "control.h"
#include "acc_test.h"
#include <sys/stat.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char root[512];
static struct cp_cert_view result;
static int pending,start_failure;
static int start(void *ctx,const struct cp_cert_request *q)
{ (void)ctx;assert(!pending);if(start_failure)return -1;cp_cert_run(root,q,&result);pending=1;return 0; }
static int poll_result(void *ctx,struct cp_cert_view *out)
{ (void)ctx;if(!pending)return 0;*out=result;pending=0;return 1; }
static void ready(void) { cp_jobs_poll(&app);assert(!app.cert_busy); }
static void frame(const char *path,const char *name) { du_render(&ui);at_save(path,name,&ui); }
static void chosen(void)
{
    at_click_widget(&ui,CP_CERT_BROWSE);assert(ui.dialog.id==CP_CERT_FILE);
    du_dialog_close(&ui);
    struct du_event e={.type=DU_EV_DIALOG,.id=CP_CERT_FILE,.index=0,.text=getenv("CP_CERT_FIXTURE")};
    assert(e.text);ui.event(&ui,&e,ui.user);ready();assert(ui.dialog.id==CP_CERT_CONFIRM);
}
static void dialog_button(unsigned i)
{ struct du_rect b=du_dialog_button(&ui,i);assert(b.w);at_click(&ui,b.x+b.w/2,b.y+b.h/2); }
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==2);snprintf(root,sizeof(root),"%s/roots",argv[1]);assert(!mkdir(root,0700));
    app.host=(struct cp_host){.cert_begin=start,.cert_poll=poll_result};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_INTERNET));
    du_post(&ui,DU_EV_SELECT,1769,5);assert(du_get(&ui,CP_CERT_OPEN));   /* upd13b: the Content tab of the strip */
    at_click_widget(&ui,CP_CERT_OPEN);ready();assert(!app.certificates.count);
    const char *lifecycle=getenv("CIUKI_CERT_LIFECYCLE_CASE");
    if(lifecycle) {
        struct du_event personal={.type=DU_EV_SELECT,.id=CP_CERT_STORE,.index=CP_CERT_PERSONAL};ui.event(&ui,&personal,ui.user);ready();
        if(strcmp(lifecycle,"start")) {
            at_click_widget(&ui,CP_CERT_PASSWORD);at_tap(&ui,0x11);assert(app.cert_request.password[0]);
            at_click_widget(&ui,CP_CERT_BROWSE);assert(ui.dialog.id==CP_CERT_FILE);du_dialog_close(&ui);
            struct du_event cancel={.type=DU_EV_DIALOG,.id=CP_CERT_FILE,.index=1};ui.event(&ui,&cancel,ui.user);
            assert(!app.cert_request.password[0] && "cancelled_certificate_chooser_erases_password");
        }
        if(strcmp(lifecycle,"cancel")) {
            at_click_widget(&ui,CP_CERT_PASSWORD);at_tap(&ui,0x11);assert(app.cert_request.password[0]);
            start_failure=1;at_click_widget(&ui,CP_CERT_REFRESH);assert(!app.cert_busy);
            assert(!app.cert_request.password[0] && "failed_certificate_callback_erases_password");
        }
        cp_detach(&app);puts("PASS certificate lifecycle: cancelled file selection and failed callback erase the UI request password");return 0;
    }
    frame(argv[1],"cp-certificates-empty");
    chosen();assert(ui.dialog.focus==1);frame(argv[1],"cp-certificate-import-confirm");
    dialog_button(1);assert(!ui.dialog.kind && !app.certificates.count);
    chosen();dialog_button(0);ready();assert(app.certificates.count==1);
    assert(!strcmp(app.certificates.rows[0].name,"CiukiOS f6-net fixture CA (test only)"));frame(argv[1],"cp-certificates-imported");
    at_click_widget(&ui,CP_CERT_DELETE);ready();assert(!result.error && !app.certificates.count);
    struct du_event store={.type=DU_EV_SELECT,.id=CP_CERT_STORE,.index=CP_CERT_PEOPLE};
    ui.event(&ui,&store,ui.user);ready();assert(!app.certificates.count);
    chosen();dialog_button(0);ready();assert(app.certificates.count==1);
    frame(argv[1],"cp-certificates-other-people");
    store.index=CP_CERT_INTERMEDIATE;ui.event(&ui,&store,ui.user);ready();assert(!app.certificates.count);
    chosen();dialog_button(0);ready();assert(app.certificates.count==1);
    store.index=CP_CERT_PUBLISHERS;ui.event(&ui,&store,ui.user);ready();assert(!app.certificates.count);
    chosen();dialog_button(0);ready();assert(app.certificates.count==1);
    store.index=CP_CERT_PERSONAL;ui.event(&ui,&store,ui.user);ready();assert(!app.certificates.count);
    du_set_text(du_get(&ui,CP_CERT_HOST),"fixture.example");
    assert(du_get(&ui,CP_CERT_PASSWORD));
    at_click_widget(&ui,CP_CERT_PASSWORD);at_tap(&ui,0x11); /* W through actual toolkit keyboard dispatch. */
    assert(!strcmp(app.cert_request.password,"w") && !strcmp(du_get(&ui,CP_CERT_PASSWORD)->text,"*"));
    frame(argv[1],"cp-certificates-personal");
    store.index=CP_CERT_ROOTS;ui.event(&ui,&store,ui.user);ready();assert(!app.certificates.count && !app.cert_request.password[0]);
    at_click_widget(&ui,CP_CERT_BACK);assert(app.internet_tab==5);
    du_post(&ui,DU_EV_ACTIVATE,1752,0);assert(ui.dialog.kind);
    frame(argv[1],"cp-content-advisor");
    ui.dialog.items[4].value=1;ui.dialog.items[5].value=1;ui.dialog.items[6].value=2;
    du_set_text(&ui.dialog.items[10],"allowed.example");dialog_button(0);
    assert(app.internet.advisor && app.internet.unrated && app.internet.ratings[0]==2 && !strcmp(app.internet.approved,"allowed.example"));
    app.machine_locked=1;du_post(&ui,DU_EV_ACTIVATE,1752,0);
    assert(ui.dialog.items[4].disabled && ui.dialog.items[10].disabled);dialog_button(1);
    cp_detach(&app);puts("PASS certificate toolkit: real import preview, fingerprint/default Cancel, durable import, list, remove and Back");
}
