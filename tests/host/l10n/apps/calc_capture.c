/* fx-l10n apps: the Calculator (Standard with its View menu, Scientific) in the
 * language of the environment. SPDX-License-Identifier: MIT */
#include "../../desktop/present_stub.h"
#include "calc.h"
#include "acc_test.h"
int main(int argc, char **argv)
{
    assert(argc == 2);
    static uint32_t pixels[CALC_W * CALC_H];
    static struct du_ui ui; static struct calc_app app;
    du_init(&ui, pixels, CALC_W, CALC_H);
    calc_attach(&app, &ui);
    du_render(&ui); at_save(argv[1], "standard", &ui);
    du_menu_open(&ui, 1, 1); du_render(&ui); at_save(argv[1], "menu-view", &ui); du_menu_close(&ui);
    calc_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = CALC_M_SCIENTIFIC}, &app);
    du_render(&ui); at_save(argv[1], "scientific", &ui);
    return 0;
}
