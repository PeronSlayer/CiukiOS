/* BO/registration lifetime for the whole 0.2.903 mono cursor and 0.6.0
 * 64x64 ARGB cursor. Device programming stays in their original callbacks.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "via_driver.h"
#include "via_cursor.h"
#include "via_screen.h"
#include "xddx.h"

static Bool mono_fail(ScrnInfoPtr scrn, const char *reason)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (via) via->native_vt_failed = TRUE;
    if (xddx_current && !xddx_current->fault) xddx_current->fault = reason;
    return FALSE;
}

Bool viaMonoReady(ScrnInfoPtr scrn)
{
    if (!viaNativeScreenReady(scrn)) return FALSE;
    VIAPtr via = VIAPTR(scrn);
    struct via_mono_cursor *mono = via->native_mono;
    if (!mono || !mono->bo || mono->bo->size < 4096 ||
        !via->FBBase || mono->CursorStart != mono->bo->offset ||
        mono->CursorStart > via->videoRambytes ||
        4096 > via->videoRambytes - mono->CursorStart ||
        drm_bo_map(scrn, mono->bo) != via->FBBase + mono->CursorStart)
        return mono_fail(scrn, "openchrome_mono_storage_invalid");
    return TRUE;
}

Bool viaMonoPreparePanel(ScrnInfoPtr scrn)
{
    if (!viaMonoReady(scrn)) return FALSE;
    struct via_mono_panel *panel = &VIAPTR(scrn)->native_mono->panel;
    int height = 0, source = 0;
    if (!viaCursorPanel(scrn, &height, &source) || height < 0 || height > 32767 ||
        source < 0 || source > 32767 || (height && !source))
        return mono_fail(scrn, "openchrome_mono_panel_invalid");
    *panel = (struct via_mono_panel){height != 0, height, source};
    return TRUE;
}

void viaMonoCursorExit(ScrnInfoPtr scrn)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    struct via_mono_cursor *mono = via ? via->native_mono : NULL;
    if (!mono || !viaNativeScreenReady(scrn)) return;
    if (mono->CursorInfoRec) xf86DestroyCursorInfoRec(mono->CursorInfoRec);
    free(mono->CursorImage);
    drm_bo_unmap(scrn, mono->bo);
    drm_bo_free(scrn, mono->bo);
    free(mono);
    via->native_mono = NULL;
}

static Bool mono_init(ScrnInfoPtr scrn)
{
    VIAPtr via = VIAPTR(scrn);
    struct xddx_screen *screen = xddx_screen(scrn);
    if (!viaNativeScreenReady(scrn) || via->native_mono || !screen || screen->cursor)
        return FALSE;
    struct via_mono_cursor *mono = calloc(1, sizeof(*mono));
    if (!mono) return FALSE;
    mono->bo = drm_bo_alloc(scrn, 4096, 16, TTM_PL_FLAG_VRAM);
    if (!mono->bo) { free(mono); return FALSE; }
    via->native_mono = mono;
    mono->CursorStart = mono->bo->offset;
    if (!viaMonoReady(scrn)) return FALSE; /* failed mapping retains storage */
    memset(mono->bo->ptr, 0, 4096);
    if (viaMonoCursorInit(scrn->pScreen)) return TRUE;
    if (xddx_current->fault) { via->native_vt_failed = TRUE; return FALSE; }
    viaMonoCursorExit(scrn);
    return FALSE;
}

void viaCursorExit(ScrnInfoPtr scrn)
{
    if (VIAPTR(scrn)->native_mono) {
        viaMonoCursorExit(scrn);
        return;
    }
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

    if (via->Chipset == VIA_CLE266 || via->Chipset == VIA_KM400)
        return mono_init(scrn);
    if (!config || !config->num_crtc || config->cursor_info)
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
