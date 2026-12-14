/* fx-l10n apps: Minesweeper (Game menu, Best Times) in the language of the environment.
 * SPDX-License-Identifier: MIT */
#include "../../desktop/present_stub.h"
#include "mines.h"
#include "acc_test.h"
int main(int argc, char **argv)
{
    assert(argc == 2);
    static uint32_t pixels[MINES_W * MINES_H];
    static struct du_ui ui; static struct mines_app app;
    du_init(&ui, pixels, MINES_W, MINES_H);
    mines_init(&app.game, 2024);
    mines_attach(&app, &ui);
    du_render(&ui); at_save(argv[1], "main", &ui);
    du_menu_open(&ui, 0, 0); du_render(&ui); at_save(argv[1], "menu-game", &ui); du_menu_close(&ui);
    mines_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = MN_BEST}, &app);
    du_render(&ui); at_save(argv[1], "best-times", &ui);
    return 0;
}
