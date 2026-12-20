/*
 * Copyright 1998-2003 VIA Technologies, Inc. All Rights Reserved.
 * Copyright 2001-2003 S3 Graphics, Inc. All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sub license,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/*************************************************************************
 *
 *  File:       via_cursor.c
 *  Content:    Hardware cursor support for VIA/S3G UniChrome
 *
 ************************************************************************/

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "via_driver.h"
#include "via_cursor.h"
#include "via_screen.h"
#include "xddx.h"
void viaMonoShowCursor(ScrnInfoPtr);
void viaMonoHideCursor(ScrnInfoPtr);

static void viaMonoLoadCursorImage(ScrnInfoPtr pScrn, unsigned char *src);
static void viaMonoSetCursorPosition(ScrnInfoPtr pScrn, int x, int y);
static void viaMonoSetCursorColors(ScrnInfoPtr pScrn, int bg, int fg);

#define MAX_CURS 32

Bool
viaMonoCursorInit(ScreenPtr pScreen)
{
    ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
    VIAPtr pVia = VIAPTR(pScrn);
    xf86CursorInfoPtr infoPtr;

    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "viaMonoCursorInit\n"));
    infoPtr = xf86CreateCursorInfoRec();
    if (!infoPtr)
        return FALSE;

    pVia->native_mono->CursorInfoRec = infoPtr;

    infoPtr->MaxWidth = MAX_CURS;
    infoPtr->MaxHeight = MAX_CURS;
    infoPtr->Flags = (HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 |
                      HARDWARE_CURSOR_AND_SOURCE_WITH_MASK |
                      /*HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK | */
                      HARDWARE_CURSOR_TRUECOLOR_AT_8BPP |
                      HARDWARE_CURSOR_INVERT_MASK |
                      HARDWARE_CURSOR_BIT_ORDER_MSBFIRST |
                      0);

    infoPtr->SetCursorColors = viaMonoSetCursorColors;
    infoPtr->SetCursorPosition = viaMonoSetCursorPosition;
    infoPtr->LoadCursorImage = viaMonoLoadCursorImage;
    infoPtr->HideCursor = viaMonoHideCursor;
    infoPtr->ShowCursor = viaMonoShowCursor;
    infoPtr->UseHWCursor = NULL;


    /* Set cursor location in frame buffer. */
    VIASETREG(VIA_REG_CURSOR_MODE, pVia->native_mono->CursorStart);

    if (!viaMonoReady(pScrn)) return FALSE;
    return xf86InitCursor(pScreen, infoPtr);
}


void
viaMonoShowCursor(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;
    CARD32 dwCursorMode;

    dwCursorMode = VIAGETREG(VIA_REG_CURSOR_MODE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Turn on hardware cursor. */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode | 0x3);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
}


void
viaMonoHideCursor(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;
    CARD32 dwCursorMode;

    dwCursorMode = VIAGETREG(VIA_REG_CURSOR_MODE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Turn cursor off. */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode & 0xFFFFFFFE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
}


static void
viaMonoLoadCursorImage(ScrnInfoPtr pScrn, unsigned char *src)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;
    CARD32 dwCursorMode;

    if (!src || !viaMonoReady(pScrn)) return;
    viaAccelSync(pScrn);
    if (!viaMonoReady(pScrn)) return;

    dwCursorMode = VIAGETREG(VIA_REG_CURSOR_MODE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Turn cursor off. */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode & 0xFFFFFFFE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Upload the cursor image to the frame buffer. */
    memcpy(pVia->FBBase + pVia->native_mono->CursorStart, src, MAX_CURS * MAX_CURS / 8 * 2);

    /* Restore cursor status */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
}

static void
viaMonoSetCursorPosition(ScrnInfoPtr pScrn, int x, int y)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;
    struct via_mono_panel *pBIOSInfo = &pVia->native_mono->panel;
    if (x < -32768 || x > 32767 || y < -32768 || y > 32767 ||
        !viaMonoPreparePanel(pScrn)) return;
    unsigned char xoff, yoff;
    CARD32 dwCursorMode;

    if (x < 0) {
        xoff = ((-x) & 0xFE);
        x = 0;
    } else {
        xoff = 0;
    }

    if (y < 0) {
        yoff = ((-y) & 0xFE);
        y = 0;
    } else {
        yoff = 0;
        /* LCD Expand Mode Cursor Y Position Re-Calculated */
        if (pBIOSInfo->scaleY) {
            y = (int)(((pBIOSInfo->panelY * y) + (pBIOSInfo->resY >> 1))
                      / pBIOSInfo->resY);
        }
    }

    /* Hide cursor before set cursor position in order to avoid ghost cursor
     * image when directly set cursor position. It should be a HW bug but
     * we can use patch by SW. */
    dwCursorMode = VIAGETREG(VIA_REG_CURSOR_MODE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Turn cursor off. */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode & 0xFFFFFFFE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    VIASETREG(VIA_REG_CURSOR_ORG, ((xoff << 16) | (yoff & 0x003f)));
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
    VIASETREG(VIA_REG_CURSOR_POS, ((x << 16) | (y & 0x07ff)));
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }

    /* Restore cursor status */
    VIASETREG(VIA_REG_CURSOR_MODE, dwCursorMode);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
}


static void
viaMonoSetCursorColors(ScrnInfoPtr pScrn, int bg, int fg)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;

    VIASETREG(VIA_REG_CURSOR_FG, fg);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
    VIASETREG(VIA_REG_CURSOR_BG, bg);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
}

void
viaMonoCursorStore(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;

    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "viaMonoCursorStore\n"));

    if (pVia->native_mono->CursorImage) {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_saved_image_retained";
        return;
    }
    pVia->native_mono->image_valid = FALSE;
    pVia->native_mono->CursorImage = xcalloc(1, 0x1000);
    if (!pVia->native_mono->CursorImage) {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_save_allocation";
        return;
    }
    memcpy(pVia->native_mono->CursorImage, pVia->FBBase + pVia->native_mono->CursorStart, 0x1000);
    pVia->native_mono->CursorFG = (CARD32) VIAGETREG(VIA_REG_CURSOR_FG);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
    pVia->native_mono->CursorBG = (CARD32) VIAGETREG(VIA_REG_CURSOR_BG);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
    pVia->native_mono->CursorMC = (CARD32) VIAGETREG(VIA_REG_CURSOR_MODE);
    if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
    pVia->native_mono->image_valid = viaMonoReady(pScrn);
}

void
viaMonoCursorRestore(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaMonoReady(pScrn)) return;

    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "viaMonoCursorRestore\n"));

    if (pVia->native_mono->CursorImage && pVia->native_mono->image_valid) {
        memcpy(pVia->FBBase + pVia->native_mono->CursorStart, pVia->native_mono->CursorImage, 0x1000);
        VIASETREG(VIA_REG_CURSOR_FG, pVia->native_mono->CursorFG);
        if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
        VIASETREG(VIA_REG_CURSOR_BG, pVia->native_mono->CursorBG);
        if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
        VIASETREG(VIA_REG_CURSOR_MODE, pVia->native_mono->CursorMC);
        if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }
        if (!viaMonoReady(pScrn)) return;
        xfree(pVia->native_mono->CursorImage);
        pVia->native_mono->image_valid = FALSE;
        pVia->native_mono->CursorImage = NULL;
    } else {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_save_invalid";
    }
}
