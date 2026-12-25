/* Private OpenChrome cursor lifetime glue. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_CURSOR_H
#define CIUKI_VIA_CURSOR_H
struct via_mono_panel { Bool scaleY; int panelY, resY; };
struct via_mono_cursor {
    struct buffer_object *bo;
    xf86CursorInfoPtr CursorInfoRec;
    unsigned CursorStart;
    void *CursorImage;
    CARD32 CursorFG, CursorBG, CursorMC;
    Bool image_valid;
    struct via_mono_panel panel;
};
Bool viaMonoCursorInit(ScreenPtr);
void viaMonoCursorExit(ScrnInfoPtr);
void viaMonoCursorStore(ScrnInfoPtr);
void viaMonoCursorRestore(ScrnInfoPtr);
Bool viaMonoReady(ScrnInfoPtr);
Bool viaMonoPreparePanel(ScrnInfoPtr);
Bool viaCursorPanel(ScrnInfoPtr, int *height, int *source);
Bool viaCursorInit(ScrnInfoPtr scrn);
void viaCursorExit(ScrnInfoPtr scrn);
#endif
