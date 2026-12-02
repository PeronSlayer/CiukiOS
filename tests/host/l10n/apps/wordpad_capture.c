/* fx-l10n apps: WordPad screens (menus, dialogs) in the language of the environment,
 * on the tests/host/desktop/wordpad_test.c fake host (640x440). SPDX-License-Identifier: MIT */
#define main wordpad_test_main
#include "../../desktop/present_stub.h"
#include "../../desktop/wordpad_test.c"
#undef main
static void activate(int id) { struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; wp_event(&ui, &e, &app); settle(); }
static void shot_menu(int menu, const char *name) { du_menu_open(&ui, menu, 0); settle(); screen(name); du_menu_close(&ui); settle(); }
int main(int argc, char **argv)
{
    assert(argc == 2); dump_prefix = argv[1];
    reset(); type("Ciuki il cane\nClassic computing, one woof at a time."); settle();
    screen("main");
    shot_menu(0, "menu-file"); shot_menu(1, "menu-edit"); shot_menu(4, "menu-format");
    activate(M_PARAGRAPH); screen("paragraph"); ESC;
    activate(M_PAGESETUP); screen("pagesetup"); ESC;
    activate(M_FIND); screen("find"); ESC;
    app.reason=NULL;wp_open_failure(&app,"E:/Lettera città.rtf",-EINVAL);
    assert(strstr(ui.dialog.text,"E:/Lettera città.rtf"));
    const char *lang=getenv("LC_MESSAGES"),*catalog=getenv("CIUKI_LOCALE_DIR");
    if(lang && strstr(lang,"it_IT") && catalog && !strstr(catalog,"missing"))
        assert(strstr(ui.dialog.text,"Impossibile aprire il file") && strstr(ui.dialog.text,"dati del documento"));
    else assert(strstr(ui.dialog.text,"document data"));
    screen("open-error");
    return 0;
}
