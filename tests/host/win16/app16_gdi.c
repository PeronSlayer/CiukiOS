/* Bind the production FreeType face provider and real printer DC.
 * Kept in its DWORD GDI translation unit (USER uses native host pointers).
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win32/gdi32/native_font.h"
#include <w32/printing.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <assert.h>
void app16_gdi_init(void) {
    /* fx-inst-win16: the fonts a program installs (AddFontResource of a TrueType file: TipTap, Letris, Pop!) go to
     * a scratch folder of the build, never into the tracked assets/fonts/liberation of the tree. */
    mkdir("build/host/win16/app-production/fonts-installed",0755);
    assert(w32_gdi_font_store("C:\\WINDOWS\\FONTS","assets/fonts/liberation","C:\\WINDOWS\\FONTS","build/host/win16/app-production/fonts-installed"));
    assert(w32_gdi_set_face_backend(w32_gdi_native_backend()));
}
DWORD W32API CreateMetaFileA(const char *),CloseMetaFile(DWORD),CopyMetaFileA(DWORD,const char *);
BOOL W32API PlayMetaFile(DWORD,DWORD),PlayMetaFileRecord(DWORD,DWORD *,const void *,unsigned);
DWORD W32API GetCurrentObject(DWORD,unsigned);
BOOL W32API CreateScalableFontResourceA(DWORD,const char *,const char *,const char *);
uint32_t app16_printer_dc(void) {return CreateDCA("WINSPOOL","Fixture printer",0,0);}
void *host_app_gdi_proc(const char *name) {
#define E(n) if(!strcmp(name,#n))return (void *)n
    E(StartDocA);E(StartPage);E(EndPage);E(EndDoc);E(SetAbortProc);
    E(CreateMetaFileA);E(CloseMetaFile);E(PlayMetaFile);E(CopyMetaFileA);E(GetCurrentObject);E(PlayMetaFileRecord);
    /* fx-is5win16: the GDI calls of compat31.c (USER.282/283, GDI.150/351/375). */
    E(GetSystemPaletteEntries);E(UnrealizeObject);E(SelectPalette);E(RealizePalette);E(ExtTextOutA);
    /* The typed GDI adapters an original setup stub reaches (SaveDC first). */
    E(Arc);E(Chord);E(CreateEllipticRgn);E(CreateFontA);E(CreateHatchBrush);E(EqualRgn);E(FillRgn);E(FrameRgn);E(GetBkMode);E(GetMapMode);E(GetPixel);E(GetPolyFillMode);E(GetROP2);E(GetStretchBltMode);E(GetTextAlign);E(GetTextCharacterExtra);E(IntersectClipRect);E(InvertRgn);E(OffsetClipRgn);E(OffsetRgn);E(PaintRgn);E(Pie);E(PtInRegion);E(RectInRegion);E(RestoreDC);E(RoundRect);E(SaveDC);E(SelectClipRgn);E(SetMapMode);E(SetPixel);E(SetPolyFillMode);E(SetROP2);E(SetRectRgn);E(SetStretchBltMode);E(SetTextAlign);E(SetTextCharacterExtra);
    /* fx-inst-win16: the GDI natives of inst16.c / gdi_extra.c. */
    E(SetWindowOrgEx);E(SetWindowExtEx);E(SetViewportOrgEx);E(SetViewportExtEx);E(GetWindowOrgEx);E(GetWindowExtEx);
    E(GetViewportOrgEx);E(GetViewportExtEx);E(SetBrushOrgEx);E(GetBrushOrgEx);E(GetCurrentPositionEx);E(GetBitmapDimensionEx);
    E(CreateDCA);E(CreateICA);E(EnumFontFamiliesA);E(GetAspectRatioFilterEx);E(UpdateColors);E(DeleteDC);
    E(OffsetWindowOrgEx);E(OffsetViewportOrgEx);E(ScaleWindowExtEx);E(ScaleViewportExtEx);E(SetBitmapDimensionEx);
    E(AddFontResourceA);E(CreateScalableFontResourceA);E(RectVisible);
    /* The painting calls of the Wise 16-bit and Microsoft Setup Toolkit setup windows. */
    E(StretchDIBits);E(SetDIBitsToDevice);E(Polygon);E(Polyline);E(CreatePolygonRgn);E(CreateBitmapIndirect);
    E(SetPaletteEntries);E(EnumFontsA);E(EnumObjects);E(EnumMetaFile);
    /* fx-inst-win16 (ACME block of inst16.c): GDI.38, 154, 156. */
    E(Escape);E(GetNearestColor);E(CreateDiscardableBitmap);
#undef E
    return 0;
}
