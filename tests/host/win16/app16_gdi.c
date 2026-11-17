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
#undef E
    return 0;
}
