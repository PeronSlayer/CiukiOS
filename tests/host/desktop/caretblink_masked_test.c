/* SPDX-License-Identifier: MIT
 * Production mask painters extracted without their service/worker I/O. */
#include "replay_base.h"
#include "caretblink_checks.h"
#include "../../../apps/control/control.h"
#include "../../../apps/libdeskui/job.h"
#include <stdio.h>
#include <string.h>
static int user_page(const struct cp_app *a) { (void)a;return 1; }
static int accounts_mode(const struct cp_app *a) { (void)a;return 0; }
static void accounts_paint(struct cp_app *a) { (void)a; }
static const char *np_description(const struct cp_app *a) { (void)a;return ""; }
#include "caretblink_mask_painters.inc"
static struct cp_app app;
static struct du_ui u;
static uint32_t pixels[640*480];
static void (*selected)(struct cp_app *);
static void paint(struct du_ui *ui,void *ctx) { (void)ui;selected(ctx); }
static void painter_phase(void)
{
    u.input_caret_on=1;u.dirty=1;du_render(&u);struct du_rect r=du_active_text_caret(&u);
    uint32_t on=pixels[r.y*640+r.x];
    u.input_caret_on=0;u.dirty=3;u.update_count=0;u.invalid=r;du_render(&u);
    assert(pixels[r.y*640+r.x]!=on);
}
static void cp_case(const char *name,int id,void (*painter)(struct cp_app *),int page,int tab)
{
    du_init(&u,pixels,640,480);app.ui=&u;app.page=page;app.internet_tab=tab;
    app.provider_active=app.np_active=app.np_password=1;
    struct du_widget *w=du_add(&u,DU_CANVAS,id,(struct du_rect){20,20,200,24},"");du_focus(&u,id);
    u.user=&app;u.paint=paint;selected=painter;painter(&app);
    assert(w->secret && !w->text[0]);caretblink_check(&u);painter_phase();
    du_release(&u);printf("PASS masked caret: %s\n",name);
}
int main(void)
{
    strcpy(app.user_request.password,"secret");strcpy(app.account_request.password,"secret");
    strcpy(app.cert_request.password,"secret");strcpy(app.dun_password,"secret");
    strcpy(app.provider_request.password,"secret");strcpy(app.np_record.head.password,"secret");
    cp_case("legacy Passwords",U_NEW,user_paint,CP_PASSWORDS,0);
    cp_case("certificate import",CP_CERT_PASSWORD,certificates_paint,CP_INTERNET,6);
    cp_case("dial-up",CP_DUN_PASSWORD,dun_paint,CP_INTERNET,7);
    cp_case("network provider",CP_PROVIDER_NEW,provider_paint,CP_NETWORK,0);
    cp_case("network administration",CP_NP_NEW,np_paint,CP_NETWORK,0);
    du_init(&u,pixels,640,480);app.ui=&u;
    const char *buttons[]={"OK","Cancel"};du_form_dialog(&u,7,"Account","",360,180,buttons,2,1);
    struct du_widget *w=du_property_control(&u,4,DU_CANVAS,UA_NEW,(struct du_rect){20,50,200,24},"");
    u.dialog.focus=4;u.dialog.paint=accounts_secret_paint;u.dialog.sheet_ctx=&app;du_render(&u);
    assert(w->secret && !w->text[0]);caretblink_check(&u);painter_phase();du_dialog_close(&u);du_release(&u);
    puts("PASS masked caret: account form dialog");
    static struct fn_objects connection;connection.ui=&u;strcpy(connection.desired.password,"secret");
    du_init(&u,pixels,640,480);u.user=&connection;u.paint=fn_paint;
    w=du_add(&u,DU_CANVAS,FN_PASSWORD,(struct du_rect){20,20,200,24},"");du_focus(&u,FN_PASSWORD);fn_paint(&u,&connection);
    assert(w->secret && !w->text[0]);caretblink_check(&u);painter_phase();du_release(&u);
    puts("PASS masked caret: Files connection password; all painter registrations retain no secret or mask text");
    return 0;
}
