/* fx-bc-ux1 (BT-14): Welcome to CiukiOS: the four Windows 98 Welcome items
 * (Register Now, Connect to the Internet, Discover, Maintain Your
 * Computer), the registration form, the tour, the "Show this screen each
 * time" setting and the desktop's launch policy for its buttons.
 * SPDX-License-Identifier: MIT */
#include "welcome.h"
#include "acc_test.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/intl.h"
#include <errno.h>

static int stored_show = 1, saves; static struct welcome_registration stored;
static char launched[2][64]; static unsigned launches;
static int load(void *ctx, int *show, struct welcome_registration *r) { (void)ctx; *show = stored_show; *r = stored; return 0; }
static int save_show(void *ctx, int show) { (void)ctx; stored_show = show; saves++; return 0; }
static int save_registration(void *ctx, const struct welcome_registration *r) { (void)ctx; stored = *r; return 0; }
static int launch(void *ctx, const char *program, const char *argument)
{
    (void)ctx; snprintf(launched[0], 64, "%s", program); snprintf(launched[1], 64, "%s", argument); launches++;
    /* Every request Welcome makes is one the desktop admits (client.c). */
    assert(desk_welcome_launch("welcome", program, argument));
    return 0;
}
static const struct welcome_host host = { NULL, load, save_show, save_registration, launch };
static void type(struct du_widget *w, const char *text) { snprintf(w->text, sizeof(w->text), "%s", text); }

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    /* The desktop's policy: only Welcome's fixed requests, only from Welcome. */
    assert(desk_welcome_launch("welcome", "control", "--panel=internet") && desk_welcome_launch("welcome", "schedtask", "--maintenance"));
    assert(!desk_welcome_launch("welcome", "control", "--panel=users") && !desk_welcome_launch("welcome", "terminal", ""));
    assert(!desk_welcome_launch("files", "control", "--panel=internet") && !desk_welcome_launch(NULL, "control", "--panel=internet"));
    assert(desk_update_restart("update", "restart", "") && !desk_update_restart("welcome", "restart", "") && !desk_update_restart("update", "restart", "x"));
    assert(desk_welcome_argument("schedtask", "--maintenance") && !desk_welcome_argument("schedtask", "--run") && !desk_welcome_argument("files", "--maintenance"));
    /* fx-updatedist: the Automatic Updates notification opens CiukiOS Update on its install page, nothing else. */
    assert(desk_welcome_argument("update", "--page=install") && !desk_welcome_argument("update", "--agent") &&
           !desk_welcome_argument("update", "--page=other") && !desk_welcome_argument("files", "--page=install"));

    static uint32_t pixels[WELCOME_W * WELCOME_H]; static struct du_ui ui; static struct welcome_app app;
    du_init(&ui, pixels, WELCOME_W, WELCOME_H); welcome_attach(&app, &ui, &host);
    assert(app.page == WELCOME_HOME && du_get(&ui, WELCOME_SHOW)->value && du_get(&ui, WELCOME_OWNER)->hidden && du_get(&ui, WELCOME_NEXT)->hidden);
    for (int i = 0; i < WELCOME_ITEMS; i++) assert(!du_get(&ui, WELCOME_ITEM_BASE + i)->hidden);
    du_render(&ui); at_save(folder, "welcome-home", &ui);
    /* Moving the focus describes the item, as the pointer does in Windows 98. */
    at_tap(&ui, DU_KEY_TAB); welcome_event(&ui, &(struct du_event){ .type = DU_EV_TICK, .id = 1 }, &app); assert(app.item == WELCOME_ITEM_INTERNET && strstr(du_get(&ui, WELCOME_TEXT)->text, "Internet Properties"));
    /* Connect to the Internet and Maintain Your Computer launch the desktop-admitted programs. */
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_INTERNET);
    assert(launches == 1 && !strcmp(launched[0], "control") && !strcmp(launched[1], "--panel=internet"));
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_MAINTAIN);
    assert(launches == 2 && !strcmp(launched[0], "schedtask") && !strcmp(launched[1], "--maintenance"));
    /* Register Now: a name is required; the registration is saved. */
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_REGISTER);
    assert(app.page == WELCOME_REGISTER && !du_get(&ui, WELCOME_OWNER)->hidden && !du_get(&ui, WELCOME_SAVE)->hidden);
    at_click_widget(&ui, WELCOME_SAVE); assert(ui.dialog.kind == DU_DLG_MESSAGE && strstr(ui.dialog.text, "Type your name")); at_tap(&ui, DU_KEY_ENTER);
    type(du_get(&ui, WELCOME_OWNER), "Alberto"); type(du_get(&ui, WELCOME_ORG), "Ciuki Labs");
    du_invalidate(&ui, (struct du_rect){ 0, 0, WELCOME_W, WELCOME_H }); du_render(&ui); at_save(folder, "welcome-register", &ui);
    at_click_widget(&ui, WELCOME_SAVE);
    assert(!strcmp(stored.owner, "Alberto") && !strcmp(stored.organization, "Ciuki Labs") && app.page == WELCOME_HOME && strstr(ui.dialog.text, "Thank you"));
    at_tap(&ui, DU_KEY_ENTER);
    /* Discover CiukiOS: six pages, Back and Next, Finish returns home. */
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_TOUR);
    assert(app.page == WELCOME_TOUR && app.tour == 0 && du_get(&ui, WELCOME_BACK)->disabled && strstr(du_get(&ui, WELCOME_TEXT)->text, "(1 of 6)"));
    du_invalidate(&ui, (struct du_rect){ 0, 0, WELCOME_W, WELCOME_H }); du_render(&ui); at_save(folder, "welcome-tour", &ui);
    for (unsigned i = 1; i < welcome_tour_count(); i++) at_click_widget(&ui, WELCOME_NEXT);
    assert(app.tour == 5 && !strcmp(du_get(&ui, WELCOME_NEXT)->text, "&Finish") && strstr(du_get(&ui, WELCOME_TEXT)->text, "CiukiOS Update"));
    at_click_widget(&ui, WELCOME_BACK); assert(app.tour == 4);
    at_click_widget(&ui, WELCOME_NEXT); at_click_widget(&ui, WELCOME_NEXT); assert(app.page == WELCOME_HOME);
    /* Show this screen each time: cleared and saved; a new window reads it. */
    at_click_widget(&ui, WELCOME_SHOW); assert(!stored_show && saves == 1);
    static struct du_ui ui2; static struct welcome_app second; static uint32_t pixels2[WELCOME_W * WELCOME_H];
    du_init(&ui2, pixels2, WELCOME_W, WELCOME_H); welcome_attach(&second, &ui2, &host);
    assert(!du_get(&ui2, WELCOME_SHOW)->value && !strcmp(second.registration.owner, "Alberto"));
    at_click_widget(&ui, WELCOME_CLOSE); assert(app.closing);
    /* Escape follows Close from home, registration and tour. A modal
     * message consumes Escape itself and leaves Welcome open. */
    for (unsigned page=0;page<3;page++) {
        second.closing=0;
        if(page==1)at_click_widget(&ui2,WELCOME_ITEM_BASE+WELCOME_ITEM_REGISTER);
        if(page==2)at_click_widget(&ui2,WELCOME_CONTENTS);
        if(page==2)at_click_widget(&ui2,WELCOME_ITEM_BASE+WELCOME_ITEM_TOUR);
        du_message(&ui2,WELCOME_D_INFO,"Info","Nested message",DU_DLG_ICON_INFO,NULL,0,0,0);
        at_tap(&ui2,DU_KEY_ESC);assert(!ui2.dialog.kind&&!second.closing);
        at_tap(&ui2,DU_KEY_ESC);assert(second.closing);
    }
    const unsigned modes[][2]={{640,480},{800,600},{1024,768}};
    for(unsigned it=0;it<2;it++)for(unsigned mode=0;mode<3;mode++){
        assert(ciuki_intl_set_language(it?"it":"en")>=0);
        du_init(&ui2,pixels2,WELCOME_W,WELCOME_H);welcome_attach(&second,&ui2,&host);du_render(&ui2);
        assert(!strcmp(du_get(&ui2,WELCOME_CLOSE)->text,it?"Chiudi":"Close"));
        unsigned w=modes[mode][0],h=modes[mode][1];uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
        for(unsigned y=0;y<WELCOME_H;y++)memcpy(screen+(size_t)(y+(h-WELCOME_H)/2)*w+(w-WELCOME_W)/2,pixels2+y*WELCOME_W,WELCOME_W*4);
        if(folder){
            char path[1024];snprintf(path,sizeof(path),"%s/setupui-welcome-%s-%ux%u.xrgb",folder,it?"it":"en",w,h);
            FILE *out=fopen(path,"wb");assert(out);assert(fwrite(screen,4,(size_t)w*h,out)==(size_t)w*h);fclose(out);
            snprintf(path,sizeof(path),"%s/setupui-welcome-%s-%ux%u.size",folder,it?"it":"en",w,h);
            out=fopen(path,"w");assert(out);fprintf(out,"%u %u\n",w,h);fclose(out);
        }
        free(screen);at_tap(&ui2,DU_KEY_ESC);assert(second.closing);
    }
    assert(ciuki_intl_set_language("en")>=0);
    puts("PASS welcome: four items, focus descriptions, Internet and Maintenance launches admitted by the desktop policy, registration, six-page tour, Show at startup");
    return 0;
}
