/* SPDX-License-Identifier: MIT
 * fx-integfix6: the state of the 3dfx board page (voodoo_page.inc), a
 * family file of the Control Panel (display-driver-model.md DM12). The
 * generic Control Panel keeps only struct cp_board (board_page.h); this
 * page's own values live here, one page per Control Panel process. */
#ifndef CP_VOODOO_PAGE_H
#define CP_VOODOO_PAGE_H
#include <stdint.h>
#include "voodoo_settings.h"
struct cpv_page {
    struct cp_voodoo_settings settings;
    unsigned mode;                       /* the Voodoo2 resolution whose refresh rate is shown */
    uint32_t loaded;                     /* the board (cp_board.id) the settings were read for; 0: read again */
    struct du_item gl_items[3], mode_items[CP_VOODOO_MODES], rate_items[CP_VOODOO_SST1_RATES + 1];   /* round 5: 6 on a Voodoo Graphics */
};
extern struct cpv_page cpv_page;
#endif
