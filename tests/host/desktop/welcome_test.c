/* fx-bc-ux1 (BT-14), fx-noregister: Welcome to CiukiOS: the three Welcome items
 * (Connect to the Internet, Discover, Maintain Your Computer; no Register Now:
 * CiukiOS is free and registers nothing), their layout and mnemonics, the
 * tour, the "Show this screen each time" setting and the desktop's launch
 * policy for its buttons.
 * SPDX-License-Identifier: MIT */
#include "welcome.h"
#include "acc_test.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/intl.h"
#include <errno.h>

static int stored_show = 1, saves;
static char launched[2][64]; static unsigned launches;
static int load(void *ctx, int *show) { (void)ctx; *show = stored_show; return 0; }
static int save_show(void *ctx, int show) { (void)ctx; stored_show = show; saves++; return 0; }
static int launch(void *ctx, const char *program, const char *argument)
{
    (void)ctx; snprintf(launched[0], 64, "%s", program); snprintf(launched[1], 64, "%s", argument); launches++;
    /* Every request Welcome makes is one the desktop admits (client.c). */
    assert(desk_welcome_launch("welcome", program, argument));
    return 0;
}
static const struct welcome_host host = { NULL, load, save_show, launch };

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
    /* fx-startcollect: Collect logs for CiukiOS reaches hwreport; no other hwreport option, nothing else gets it. */
    assert(desk_welcome_argument("hwreport", "--collect") && !desk_welcome_argument("hwreport", "--rescue") &&
           !desk_welcome_argument("hwreport", "--text-fd=3") && !desk_welcome_argument("files", "--collect"));

    static uint32_t pixels[WELCOME_W * WELCOME_H]; static struct du_ui ui; static struct welcome_app app;
    du_init(&ui, pixels, WELCOME_W, WELCOME_H); welcome_attach(&app, &ui, &host);
    assert(app.page == WELCOME_HOME && du_get(&ui, WELCOME_SHOW)->value && du_get(&ui, WELCOME_NEXT)->hidden);
    /* fx-noregister: three items, the first one (Connect to the Internet) selected with its description shown when
     * the window opens, and no gap where Register Now was: the buttons start at the top of the list, one pitch apart. */
    assert(WELCOME_ITEMS == 3 && WELCOME_ITEM_INTERNET == 0 && app.item == WELCOME_ITEM_INTERNET);
    assert(du_get(&ui, WELCOME_ITEM_BASE + WELCOME_ITEMS) == NULL || WELCOME_ITEM_BASE + WELCOME_ITEMS == WELCOME_TEXT);
    assert(du_get(&ui, WELCOME_TEXT) && strstr(du_get(&ui, WELCOME_TEXT)->text, "Internet Properties") && !du_get(&ui, WELCOME_TEXT)->hidden);
    /* fx-uipolish (fx-noregister review r1): the keyboard starts on Close, the default button; Enter on the opened
     * window must not run a side action (it opened Internet Properties when the focus was on Connect). */
    {
        static struct du_ui fresh; static struct welcome_app opened; static uint32_t fresh_pixels[WELCOME_W * WELCOME_H];
        du_init(&fresh, fresh_pixels, WELCOME_W, WELCOME_H); welcome_attach(&opened, &fresh, &host);
        at_tap(&fresh, DU_KEY_ENTER);
        if (launches || !opened.closing)
            fprintf(stderr, "Enter on the opened Welcome window: launches=%u (%s %s) closing=%d\n", launches, launched[0], launched[1], opened.closing);
        assert(!launches && opened.closing && opened.page == WELCOME_HOME);
        /* Space on the focused Close closes too; nothing was launched. */
        du_init(&fresh, fresh_pixels, WELCOME_W, WELCOME_H); welcome_attach(&opened, &fresh, &host);
        at_tap(&fresh, DU_KEY_SPACE); assert(!launches && opened.closing);
        /* Tab (geometric order: Close sits 2 px above the check box) passes the check box and reaches the first
         * item; Enter on it is then the user's choice. */
        du_init(&fresh, fresh_pixels, WELCOME_W, WELCOME_H); welcome_attach(&opened, &fresh, &host);
        at_tap(&fresh, DU_KEY_TAB); assert(fresh.focus >= 0 && fresh.widgets[fresh.focus].id == WELCOME_SHOW);
        at_tap(&fresh, DU_KEY_TAB);
        assert(fresh.focus >= 0 && fresh.widgets[fresh.focus].id == WELCOME_ITEM_BASE + WELCOME_ITEM_INTERNET && !opened.closing);
        at_tap(&fresh, DU_KEY_ENTER);
        assert(launches == 1 && !strcmp(launched[0], "control") && !strcmp(launched[1], "--panel=internet") && !opened.closing);
        launches = 0; launched[0][0] = launched[1][0] = 0;
    }
    assert(ui.focus >= 0 && ui.widgets[ui.focus].id == WELCOME_CLOSE && du_get(&ui, WELCOME_CLOSE)->def);
    for (int i = 0; i < WELCOME_ITEMS; i++) {
        struct du_widget *b = du_get(&ui, WELCOME_ITEM_BASE + i);
        assert(b && !b->hidden && b->box.x == 20 && b->box.w == 200 && b->box.h == 36 && b->box.y == 80 + i * 46);
    }
    assert(!strcmp(du_get(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_INTERNET)->text, "&Connect to the Internet") &&
           !strcmp(du_get(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_TOUR)->text, "&Discover CiukiOS") &&
           !strcmp(du_get(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_MAINTAIN)->text, "&Maintain Your Computer"));
    /* Nothing of the registration is left in the window or in its text. */
    for (unsigned i = 0; i < ui.count; i++) assert(!strstr(ui.widgets[i].text, "egister") && !strstr(ui.widgets[i].text, "rganization"));
    for (int i = 0; i < WELCOME_ITEMS; i++) assert(!strstr(welcome_item_labels[i], "egister"));
    /* The mnemonics of the visible widgets are unique and reach the right item (C, D and M); the hidden tour buttons
     * (&Contents shares C with Connect) take no part on the home page. */
    {
        const char letters[] = "cdmsb"; const int ids[] = { WELCOME_ITEM_BASE + WELCOME_ITEM_INTERNET, WELCOME_ITEM_BASE + WELCOME_ITEM_TOUR,
                                                             WELCOME_ITEM_BASE + WELCOME_ITEM_MAINTAIN, WELCOME_SHOW, -1 };
        for (unsigned k = 0; letters[k]; k++) {
            int at = du_nav_mnemonic(ui.widgets, ui.count, -1, (unsigned char)letters[k]);
            if (ids[k] < 0) assert(at < 0); else assert(at >= 0 && ui.widgets[at].id == ids[k]);
            unsigned sharing = 0;
            for (unsigned i = 0; i < ui.count; i++) if (!ui.widgets[i].hidden && du_mnemonic(ui.widgets[i].text) == (unsigned char)letters[k]) sharing++;
            assert(sharing == (ids[k] < 0 ? 0u : 1u));
        }
    }
    du_render(&ui); at_save(folder, "welcome-home", &ui);
    /* Moving the focus describes the item, as the pointer does in Windows 98. */
    welcome_event(&ui, &(struct du_event){ .type = DU_EV_TICK, .id = 1 }, &app); assert(app.item == WELCOME_ITEM_INTERNET);
    at_tap(&ui, DU_KEY_TAB); at_tap(&ui, DU_KEY_TAB);
    welcome_event(&ui, &(struct du_event){ .type = DU_EV_TICK, .id = 1 }, &app); assert(app.item == WELCOME_ITEM_INTERNET);
    at_tap(&ui, DU_KEY_TAB); welcome_event(&ui, &(struct du_event){ .type = DU_EV_TICK, .id = 1 }, &app); assert(app.item == WELCOME_ITEM_TOUR && strstr(du_get(&ui, WELCOME_TEXT)->text, "Take a tour"));
    /* Connect to the Internet and Maintain Your Computer launch the desktop-admitted programs. */
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_INTERNET);
    assert(launches == 1 && !strcmp(launched[0], "control") && !strcmp(launched[1], "--panel=internet"));
    at_click_widget(&ui, WELCOME_ITEM_BASE + WELCOME_ITEM_MAINTAIN);
    assert(launches == 2 && !strcmp(launched[0], "schedtask") && !strcmp(launched[1], "--maintenance"));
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
    assert(!du_get(&ui2, WELCOME_SHOW)->value && second.item == WELCOME_ITEM_INTERNET);
    at_click_widget(&ui, WELCOME_CLOSE); assert(app.closing);
    /* Escape follows Close from home and the tour. A modal
     * message consumes Escape itself and leaves Welcome open. */
    for (unsigned page=0;page<2;page++) {
        second.closing=0;
        if(page==1)at_click_widget(&ui2,WELCOME_ITEM_BASE+WELCOME_ITEM_TOUR);
        du_message(&ui2,WELCOME_D_INFO,"Info","Nested message",DU_DLG_ICON_INFO,NULL,0,0,0);
        at_tap(&ui2,DU_KEY_ESC);assert(!ui2.dialog.kind&&!second.closing);
        at_tap(&ui2,DU_KEY_ESC);assert(second.closing);
    }
    /* fx-uipolish item 4: every item description and tour page fits its text box (8 px margins, as welcome_paint
     * draws it) in both languages; a page that does not fit would be clipped at the box's bottom edge. */
    for (unsigned it = 0; it < 2; it++) {
        assert(ciuki_intl_set_language(it ? "it" : "en") >= 0);
        static struct du_ui fit; static struct welcome_app fitted; static uint32_t fit_pixels[WELCOME_W * WELCOME_H];
        du_init(&fit, fit_pixels, WELCOME_W, WELCOME_H); welcome_attach(&fitted, &fit, &host);
        int pitch = desk_font_line(desk_theme->font_ui) + 1; unsigned checked = 0;
        for (int page = 0; page < WELCOME_ITEMS + WELCOME_TOUR_PAGES; page++) {
            if (page < WELCOME_ITEMS) {
                du_focus(&fit, WELCOME_ITEM_BASE + page);
                welcome_event(&fit, &(struct du_event){ .type = DU_EV_TICK, .id = 1 }, &fitted);
                assert(fitted.item == page);
            } else if (page == WELCOME_ITEMS) at_click_widget(&fit, WELCOME_ITEM_BASE + WELCOME_ITEM_TOUR);
            else at_click_widget(&fit, WELCOME_NEXT);
            const struct du_widget *t = du_get(&fit, WELCOME_TEXT);
            int lines = du_text_wrap(NULL, (struct du_rect){ 0, 0, t->box.w - 16, t->box.h - 16 }, t->text, 0);
            if (lines * pitch > t->box.h - 16)
                fprintf(stderr, "Welcome %s page %d: %d lines of %d px in a %d px box\n", it ? "it" : "en", page, lines, pitch, t->box.h - 16);
            assert(t->text[0] && lines * pitch <= t->box.h - 16);
            checked++;
        }
        assert(checked == WELCOME_ITEMS + WELCOME_TOUR_PAGES && fitted.page == WELCOME_TOUR && fitted.tour == WELCOME_TOUR_PAGES - 1);
    }
    assert(ciuki_intl_set_language("en") >= 0);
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
    puts("PASS welcome: Close focused at opening (Enter launches nothing), three items, focus descriptions, Internet and Maintenance launches admitted by the desktop policy, three items (no registration), six-page tour, Show at startup");
    return 0;
}
