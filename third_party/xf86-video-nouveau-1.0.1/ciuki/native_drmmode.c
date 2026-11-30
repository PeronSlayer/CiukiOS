/* Original unit plus native stopped-screen disposal. SPDX-License-Identifier: MIT */
/* The server's one wakeup pass (xddx/events.c xddx_dispatch) hands every
 * wakeup handler its native descriptor-token set, not a select bitmap (the
 * ATI port reads it through its generated adaptation). drmmode_wakeup_handler
 * names it fd_set and tests it with FD_ISSET: both name the token set and
 * its test in this unit only (PATCHES.md item 12). */
#include "config.h"
#include <sys/select.h>
#include "xddx_events.h"
#undef FD_ISSET
#define fd_set struct xddx_fd_set
#define FD_ISSET(fd, set) xddx_fd_isset((fd), (set))
#include "../src/drmmode_display.c"
#undef fd_set
#undef FD_ISSET
void nouveau_ddx_kms_dispose(ScrnInfoPtr scrn)
{
    if (!scrn || !scrn->privates || xf86CrtcConfigPrivateIndex < 0) return;
    xf86CrtcConfigPtr c = XF86_CRTC_CONFIG_PTR(scrn);
    if (!c) return;
    drmmode_ptr mode = c->num_crtc ? ((drmmode_crtc_private_ptr)c->crtc[0]->driver_private)->drmmode : NULL;
    while (c->num_output) {
        xf86OutputPtr output = c->output[c->num_output - 1];
        drmmode_output_private_ptr o = output->driver_private;
        if (o) {
            drmModeFreeEncoder(o->mode_encoder);
            /* Upstream destroy frees each property's contents, but omits
             * the enclosing array (the X allocation collector owns it). */
        }
        xf86OutputDestroy(output);
    }
    while (c->num_crtc) {
        xf86CrtcPtr crtc = c->crtc[c->num_crtc - 1];
        drmmode_crtc_private_ptr d = crtc->driver_private;
        if (d) {
            if (d->rotate_pixmap || d->rotate_bo)
                drmmode_crtc_shadow_destroy(crtc, d->rotate_pixmap, d->rotate_bo);
            nouveau_bo_ref(NULL, &d->cursor);
            drmModeFreeCrtc(d->mode_crtc);
            free(d); crtc->driver_private = NULL;
        }
        xf86CrtcDestroy(crtc);
    }
    if (mode) { drmModeFreeResources(mode->mode_res); free(mode); }
}
