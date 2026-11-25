/* Pinned DGA mode republication, using native screen registrations only.
 * No X client, framebuffer open or hardware ownership endpoint.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86Modes.h"

#include "gen/xf86DiDGA.c.inc"
Bool _xf86_di_dga_reinit_internal(ScreenPtr screen)
{
    if (!xddx_current || xddx_current->fault || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    if (!DGAAvailable(screen->myNum)) return TRUE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!scrn || scrn != xddx_current->screens[screen->myNum].scrn ||
        scrn->pScreen != screen || !scrn->privates || xf86CrtcConfigPrivateIndex < 0 ||
        xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES ||
        !XF86_CRTC_CONFIG_PTR(scrn) ||
        (scrn->bitsPerPixel != 8 && scrn->bitsPerPixel != 16 && scrn->bitsPerPixel != 24 && scrn->bitsPerPixel != 32))
        return FALSE;
    DisplayModePtr mode = scrn->modes;
    unsigned count = 0;
    while (mode) {
        if (++count > 512 || mode->HDisplay < 1 || mode->HDisplay > 8192 ||
            mode->VDisplay < 1 || mode->VDisplay > 8192) return FALSE;
        mode = mode->next;
        if (mode == scrn->modes) break;
    }
    return count && xddx_dga_reinit_core(screen);
}
