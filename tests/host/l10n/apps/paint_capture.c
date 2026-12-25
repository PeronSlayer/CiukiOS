/* fx-l10n apps: Paint screens (tool box, Image menu, Attributes) in the language of
 * the environment. SPDX-License-Identifier: MIT */
#include "../../desktop/present_stub.h"
#include "../../../apps/paint/paint.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../desktop/acc_test.h"
static struct du_ui ui;
static uint32_t pixels[PAINT_W * PAINT_H + 1];
static const char *out;
static void shot(const char *name) { du_render(&ui); at_save(out, name, &ui); }
int main(int argc, char **argv)
{
    assert(argc == 2); out = argv[1];
    du_init(&ui, pixels, PAINT_W, PAINT_H); assert(!paint_attach(&ui));
    at_click_widget(&ui, P_TOOL + T_RECT);
    shot("main");
    du_menu_open(&ui, 3, 0); shot("menu-image"); du_menu_close(&ui); du_render(&ui);
    paint_command(M_ATTR); shot("attributes"); du_dialog_close(&ui);
    return 0;
}
