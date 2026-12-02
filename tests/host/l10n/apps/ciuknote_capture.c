/* fx-l10n apps: CiukNote screens (menus, Find bar, save prompt) in the language of the
 * environment, on the tests/host/desktop/ciuknote_test.c fake host (640x440). SPDX-License-Identifier: MIT */
#define main ciuknote_test_main
#include "../../desktop/present_stub.h"
#include "../../desktop/ciuknote_test.c"
#undef main
static void activate(int id) { struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; cn_event(&ui, &e, &app); settle(); }
static void shot_menu(int menu, const char *name) { du_menu_open(&ui, menu, 0); settle(); screen(name); du_menu_close(&ui); settle(); }
int main(int argc, char **argv)
{
    assert(argc == 2); dump_prefix = argv[1];
    reset(0); type("Ciuki il cane"); settle();
    screen("main");
    shot_menu(0, "menu-file"); shot_menu(1, "menu-edit");
    activate(M_REPLACE); screen("replace-bar"); ESC;
    activate(M_NEW); screen("prompt-changes");
    return 0;
}
