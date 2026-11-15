/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The complete production Wine reader, with only file/GDI host seams.
 * No drawing result is claimed by this parser test. */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "winhelp.h"
#include "wine/debug.h"
unsigned char __cdecl __wine_dbg_get_channel_flags(struct __wine_debug_channel *channel)
{ (void)channel;return 0xff; }
int __cdecl __wine_dbg_header(enum __wine_debug_class cls,struct __wine_debug_channel *channel,const char *function)
{ (void)cls;(void)channel;fprintf(stderr,"%s: ",function);return 0; }
int __cdecl __wine_dbg_output(const char *text) { return fputs(text,stderr); }
const char *__cdecl __wine_dbg_strdup(const char *text)
{ static char buffer[2048];snprintf(buffer,sizeof(buffer),"%s",text);return buffer; }
BOOL WINAPI IsBadStringPtrA(LPCSTR text,UINT_PTR max) { (void)max;return !text; }
HFILE WINAPI OpenFile(LPCSTR name,OFSTRUCT *info,UINT mode)
{ (void)info;assert(mode==OF_READ);return open(name,O_RDONLY); }
LONG WINAPI _hread(HFILE file,LPVOID data,LONG size) { return read(file,data,size); }
HFILE WINAPI _lclose(HFILE file) { return close(file); }
HICON WINAPI CreateIconFromResourceEx(LPBYTE bytes,DWORD size,BOOL icon,DWORD version,INT w,INT h,UINT flags)
{ (void)bytes;(void)size;(void)icon;(void)version;(void)w;(void)h;(void)flags;return NULL; }
BOOL WINAPI DestroyIcon(HICON icon) { assert(!icon);return FALSE; }
BOOL WINAPI DeleteObject(HGDIOBJ object) { assert(!object);return FALSE; }
BOOL WINAPI DeleteEnhMetaFile(HENHMETAFILE object) { assert(!object);return FALSE; }
int main(int argc,char **argv)
{
    ULONG relative;
    HLPFILE *file;
    HLPFILE_PAGE *page;
    BYTE *first,*end;
    DWORD expected=0;
    assert(argc==2);
    file=HLPFILE_ReadHlpFile(argv[1]);assert(file);
    assert(file->first_page && file->first_page->next);
    page=HLPFILE_PageByMap(file,42,&relative);assert(page && page->lpszTitle);
    assert(HLPFILE_FindSubFile(file,"|KWBTREE",&first,&end) && end>first);
    assert(HLPFILE_FindSubFile(file,"|KWDATA",&first,&end) && end>first);
    assert(HLPFILE_PageByHash(file,HLPFILE_Hash("second"),&relative)==page);
    for (unsigned i=0;i<40;i++) expected=expected*43+17;
    assert((DWORD)HLPFILE_Hash("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")==expected);
    HLPFILE_FreeHlpFile(file);
    puts("PASS production Wine HLP reader: real authored container, two topics, context map, hash and keyword streams");
    fflush(stdout);return 0;
}
