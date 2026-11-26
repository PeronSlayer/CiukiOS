/* The release's 64x64 ARGB setup, with fallible BO/registration lifetime.
 * Register programming remains in the original IGA callbacks.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "via_driver.h"
#include "via_cursor.h"

void viaCursorExit(ScrnInfoPtr scrn)
{
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    xf86_cursors_fini(scrn->pScreen);
    if (!config) return;
    for (int i = 0; i < config->num_crtc; i++) {
        drmmode_crtc_private_ptr iga = config->crtc[i]->driver_private;
        if (iga && iga->cursor_bo) {
            drm_bo_free(scrn, iga->cursor_bo);
            iga->cursor_bo = NULL;
        }
    }
}

Bool viaCursorInit(ScrnInfoPtr scrn)
{
    VIAPtr via = VIAPTR(scrn);
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    const unsigned size = 64, bytes = 64 * 64 * sizeof(CARD32);
    int flags = HARDWARE_CURSOR_AND_SOURCE_WITH_MASK |
                HARDWARE_CURSOR_TRUECOLOR_AT_8BPP |
                HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64 | HARDWARE_CURSOR_ARGB;

    /* The release registers no mono loader for its 32-pixel BO. Its ARGB
     * callbacks cannot implement that format. Keep software fallback until
     * an upstream mono path has been supplied and qualified. */
    if (!config || !config->num_crtc || config->cursor_info ||
        via->Chipset == VIA_CLE266 || via->Chipset == VIA_KM400)
        return FALSE;
    for (int i = 0; i < config->num_crtc; i++) {
        drmmode_crtc_private_ptr iga = config->crtc[i]->driver_private;
        if (!iga || iga->cursor_bo) return FALSE;
    }
    for (int i = 0; i < config->num_crtc; i++) {
        drmmode_crtc_private_ptr iga = config->crtc[i]->driver_private;
        iga->cursor_bo = drm_bo_alloc(scrn, bytes, 16, TTM_PL_FLAG_VRAM);
        if (!iga->cursor_bo) goto fail;
        void *image = drm_bo_map(scrn, iga->cursor_bo);
        if (!image) goto fail;
        memset(image, 0, bytes);
        drm_bo_unmap(scrn, iga->cursor_bo);
    }
    if (!xf86_cursors_init(scrn->pScreen, size, size, flags)) goto fail;
    return TRUE;
fail:
    viaCursorExit(scrn);
    return FALSE;
}
