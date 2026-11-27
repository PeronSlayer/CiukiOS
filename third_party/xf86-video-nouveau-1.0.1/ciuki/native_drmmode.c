/* Original unit plus native stopped-screen disposal. SPDX-License-Identifier: MIT */
#include "../src/drmmode_display.c"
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
