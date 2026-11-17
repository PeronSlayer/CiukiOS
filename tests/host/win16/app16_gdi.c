/* Bind the production FreeType face provider and real printer DC.
 * Kept in its DWORD GDI translation unit (USER uses native host pointers).
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win32/gdi32/native_font.h"
#include <w32/printing.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
void app16_gdi_init(void) {
    assert(w32_gdi_font_store("C:\\WINDOWS\\FONTS","assets/fonts/liberation","C:\\WINDOWS\\FONTS","assets/fonts/liberation"));
    assert(w32_gdi_set_face_backend(w32_gdi_native_backend()));
}
DWORD W32API CreateMetaFileA(const char *),CloseMetaFile(DWORD),CopyMetaFileA(DWORD,const char *);
BOOL W32API PlayMetaFile(DWORD,DWORD),PlayMetaFileRecord(DWORD,DWORD *,const void *,unsigned);
DWORD W32API GetCurrentObject(DWORD,unsigned);
uint32_t app16_printer_dc(void) {return CreateDCA("WINSPOOL","Fixture printer",0,0);}
void *host_app_gdi_proc(const char *name) {
#define E(n) if(!strcmp(name,#n))return (void *)n
    E(StartDocA);E(StartPage);E(EndPage);E(EndDoc);E(SetAbortProc);
    E(CreateMetaFileA);E(CloseMetaFile);E(PlayMetaFile);E(CopyMetaFileA);E(GetCurrentObject);E(PlayMetaFileRecord);
    /* fx-is5win16: the GDI calls of compat31.c (USER.282/283, GDI.150/351/375). */
    E(GetSystemPaletteEntries);E(UnrealizeObject);E(SelectPalette);E(RealizePalette);E(ExtTextOutA);
    /* The typed GDI adapters an original setup stub reaches (SaveDC first). */
    E(Arc);E(Chord);E(CreateEllipticRgn);E(CreateFontA);E(CreateHatchBrush);E(EqualRgn);E(FillRgn);E(FrameRgn);E(GetBkMode);E(GetMapMode);E(GetPixel);E(GetPolyFillMode);E(GetROP2);E(GetStretchBltMode);E(GetTextAlign);E(GetTextCharacterExtra);E(IntersectClipRect);E(InvertRgn);E(OffsetClipRgn);E(OffsetRgn);E(PaintRgn);E(Pie);E(PtInRegion);E(RectInRegion);E(RestoreDC);E(RoundRect);E(SaveDC);E(SelectClipRgn);E(SetMapMode);E(SetPixel);E(SetPolyFillMode);E(SetROP2);E(SetRectRgn);E(SetStretchBltMode);E(SetTextAlign);E(SetTextCharacterExtra);
#undef E
    return 0;
}
