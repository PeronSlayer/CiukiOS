/* Authored Windows 98 PIF through the production codec. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_PIF_FIXTURE_H
#define CIUKI_AREATEST_PIF_FIXTURE_H
#pragma push_macro("_")
#pragma push_macro("N_")
#undef _
#undef N_
#include "../dosbox/pif.h"
#pragma pop_macro("N_")
#pragma pop_macro("_")
static inline int at_pif_fixture(uint8_t out[DOSBOX_PIF_BYTES])
{
    struct dosbox_profile p;
    dosbox_profile_default(&p,"C:\\AREAPIF.COM");
    p.conventional=200;p.ems=DOSBOX_MEMORY_NONE;p.xms=1024;p.dpmi=2048;
    p.screen=DOSBOX_SCREEN_WINDOW;p.quickedit=1;p.font=DOSBOX_FONT_RASTER;
    p.suggest=0;
    return dosbox_pif_export(&p,"CiukiOS area PIF",out)==DOSBOX_PIF_BYTES ? 0:-1;
}
#endif
