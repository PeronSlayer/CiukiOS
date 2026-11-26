/* SPDX-License-Identifier: MIT
 * fx-integfix6 (docs/design/display-driver-model.md DM12): the declarative
 * registration of the add-in board pages of Display Properties
 * (board_page.h), as the Windows 98 Display\shellex\PropertySheetHandlers
 * key lists the boards' property sheet handlers. Included once, by app.c,
 * after the helpers the pages use; each provider is a family file. */
#ifndef CP_BOARD_PAGES_H
#define CP_BOARD_PAGES_H
#include "board_page.h"
#include "voodoo_page.inc" /* declarative registration */
static const struct cp_board_page *const cp_board_pages[] = {
    &cpv_board_page, /* declarative registration */
};
#endif
