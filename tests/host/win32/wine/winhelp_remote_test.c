/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Execute the production receiver with a deterministic window transport.
 * The format reader/layout are covered separately; this checks copied
 * arguments, command effects, ownership and failure paths, not pixels. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "winnls.h"
#include "winhelp.h"
#include "winhelp_wire.h"

WINHELP_GLOBALS Globals;
static WINHELP_WINDOW main_window;
static HLPFILE_WINDOWINFO main_info;
static HLPFILE document;
static HLPFILE_PAGE topic;
static unsigned opens, popups, macros, exits, indices, positions, refs;
static POINT last_origin;
static SIZE last_size;
static ULONG last_context;
static char window_name[40];
static BYTE keyword_tree[80], keyword_data[64];

HLPFILE *WINHELP_LookupHelpFile(LPCSTR file)
{ if (!file || strcmp(file,"fixture.hlp")) return NULL; refs++; return &document; }
void HLPFILE_FreeHlpFile(HLPFILE *file)
{ assert(file==&document && refs); refs--; }
HLPFILE_PAGE *HLPFILE_PageByMap(HLPFILE *file,LONG value,ULONG *relative)
{ assert(file==&document); last_context=value; *relative=0; return value==42 ? &topic : NULL; }
HLPFILE_PAGE *HLPFILE_PageByHash(HLPFILE *file,LONG value,ULONG *relative)
{ assert(file==&document); last_context=value; *relative=0; return &topic; }
HLPFILE_PAGE *HLPFILE_PageByOffset(HLPFILE *file,LONG value,ULONG *relative)
{ assert(file==&document); last_context=value; *relative=0; return &topic; }
HLPFILE_WINDOWINFO *WINHELP_GetWindowInfo(HLPFILE *file,LPCSTR name)
{ assert(file==&document); snprintf(window_name,sizeof(window_name),"%s",name); return strcmp(name,"missing") ? &main_info : NULL; }
BOOL WINHELP_OpenHelpWindow(HLPFILE_PAGE *(*lookup)(HLPFILE *,LONG,ULONG *),HLPFILE *file,LONG value,HLPFILE_WINDOWINFO *info,int show)
{ ULONG r; (void)info; (void)show; if (!lookup(file,value,&r)) return FALSE; opens++; main_window.page=&topic; return TRUE; }
BOOL WINHELP_CreateHelpWindow(WINHELP_WNDPAGE *page,int show,BOOL remember)
{
    (void)show; (void)remember; assert(page->page==&topic);
    assert(page->wininfo->win_style&WS_POPUP); last_origin=page->wininfo->origin; popups++;
    /* Emulate releasing the window's page reference on close. */
    document.wRefCount--; return TRUE;
}
void MACRO_Exit(void) { exits++; }
void MACRO_HelpOn(void) {}
void MACRO_JumpContents(LPCSTR file,LPCSTR window)
{ assert(!strcmp(file,"fixture.hlp")); (void)window; main_window.page=&topic; }
/* Only the symbol resolver is a seam: lexical parsing, parameter validation,
 * macro sequencing and dispatch execute the production Wine lexer. */
WINHELP_WINDOW *WINHELP_GrabWindow(WINHELP_WINDOW *window)
{ assert(window==&main_window); return window; }
BOOL WINHELP_ReleaseWindow(WINHELP_WINDOW *window)
{ assert(window==&main_window); return TRUE; }
static void WINAPI count_macro(void) { macros++; }
static void WINAPI position_macro(void *x,void *y,void *w,void *h,void *show,void *name)
{ assert(WINHELP_RemotePosition(NULL,name,(intptr_t)x,(intptr_t)y,(intptr_t)w,(intptr_t)h,(intptr_t)show)); }
static void WINAPI popup_macro(void *file,void *context)
{ assert(WINHELP_RemotePopup(HLPFILE_PageByMap,file,(intptr_t)context)); }
int MACRO_Lookup(const char *name,struct lexret *value)
{
    memset(value,0,sizeof(*value));
    if (!strcmp(name,"Back") || !strcmp(name,"Next")) { value->function=(FARPROC)count_macro; value->proto=""; }
    else if (!strcmp(name,"PositionWindow")) { value->function=(FARPROC)position_macro; value->proto="IIUUUS"; }
    else if (!strcmp(name,"PopupContext")) { value->function=(FARPROC)popup_macro; value->proto="SU"; }
    else return IDENTIFIER;
    return VOID_FUNCTION;
}
BOOL WINHELP_CreateIndexWindow(BOOL search) { assert(!search); indices++; return TRUE; }
BOOL HLPFILE_FindSubFile(HLPFILE *file,LPCSTR name,BYTE **start,BYTE **end)
{
    assert(file==&document);
    if (!strcmp(name,"|KWBTREE") || !strcmp(name,"|AWBTREE")) { *start=keyword_tree; *end=keyword_tree+sizeof(keyword_tree); return TRUE; }
    if (!strcmp(name,"|KWDATA") || !strcmp(name,"|AWDATA")) { *start=keyword_data; *end=keyword_data+sizeof(keyword_data); return TRUE; }
    return FALSE;
}
void HLPFILE_BPTreeEnum(BYTE *tree,HLPFILE_BPTreeCallback callback,void *cookie)
{ void *next=NULL; callback(tree,&next,cookie); assert(next==tree+12); }
INT WINAPI lstrcmpiA(LPCSTR a,LPCSTR b) { return strcasecmp(a,b); }
INT WINAPI CompareStringA(LCID locale,DWORD flags,LPCSTR a,INT na,LPCSTR b,INT nb)
{ (void)locale; (void)flags; return na==nb && !strncasecmp(a,b,na) ? CSTR_EQUAL : CSTR_LESS_THAN; }
INT WINAPI GetSystemMetrics(INT metric) { return metric==SM_CXSCREEN ? 1280 : 800; }
BOOL WINAPI GetWindowRect(HWND h,RECT *rect) { (void)h; *rect=(RECT){0,0,800,600}; return TRUE; }
BOOL WINAPI GetCursorPos(POINT *at) { *at=(POINT){320,240}; return TRUE; }
BOOL WINAPI SetWindowPos(HWND h,HWND after,INT x,INT y,INT w,INT hgt,UINT flags)
{ (void)h; (void)after; (void)flags; positions++; last_origin=(POINT){x,y}; last_size=(SIZE){w,hgt}; return TRUE; }
BOOL WINAPI ShowWindow(HWND h,INT show) { (void)h; (void)show; return TRUE; }

static LRESULT command(HWND sender,unsigned cmd,uint32_t value,const char *file,const void *extra,size_t bytes)
{
    unsigned char buffer[512];
    size_t n=ciuki_wh_encode(buffer,sizeof(buffer),cmd,value,file,extra,bytes);
    COPYDATASTRUCT copy={CIUKI_WINHELP_MAGIC,(DWORD)n,buffer};
    assert(n); return WINHELP_RemoteCommand(sender,&copy);
}
int main(void)
{
    HWND a=(HWND)(uintptr_t)1,b=(HWND)(uintptr_t)2;
    unsigned char position[32]={0},multi[12]={0},bad[32]={0};
    struct ciuki_winhelp_request decoded;
    COPYDATASTRUCT copy={CIUKI_WINHELP_MAGIC,sizeof(bad),bad};
    main_info.name[0]='m'; strcpy(main_info.name,"main");
    main_window.info=&main_info; main_window.hMainWnd=(HWND)(uintptr_t)3;
    main_window.page=&topic; topic.file=&document;
    Globals.active_win=Globals.win_list=&main_window;
    memcpy(keyword_tree,"Alpha",6); ciuki_wh_put16(keyword_tree+6,1); ciuki_wh_put32(keyword_tree+8,0);
    ciuki_wh_put32(keyword_data+9,1234);
    assert(command(a,HELP_CONTEXT,42,"fixture.hlp",NULL,0)); assert(opens==1 && last_context==42);
    assert(!command(a,HELP_CONTEXT,43,"fixture.hlp",NULL,0));
    assert(!command(a,HELP_CONTEXT,42,"absent.hlp",NULL,0));
    assert(command(a,HELP_CONTEXT,42,"fixture.hlp>secondary",NULL,0)); assert(!strcmp(window_name,"secondary"));
    assert(command(a,HELP_COMMAND,0xdeadbeef,"fixture.hlp","Back();Next()",14));
    assert(macros==2);
    assert(MACRO_ExecuteMacro(&main_window,"PositionWindow(256,128,512,512,5,`main')"));
    assert(positions==1 && last_origin.x==320 && last_size.cx==640); positions=0;
    assert(MACRO_ExecuteMacro(&main_window,"PopupContext(`fixture.hlp',42)")); assert(popups==1); popups=0;
    assert(!MACRO_ExecuteMacro(&main_window,"PositionWindow(`invalid')"));
    assert(!MACRO_ExecuteMacro(&main_window,"PopupContext(`unterminated,42)"));
    assert(!MACRO_ExecuteMacro(&main_window,"UnknownMacro()"));
    assert(MACRO_ExecuteMacro(&main_window,"Back();Next()")); assert(macros==4);
    assert(!command(a,HELP_COMMAND,0,"fixture.hlp","not terminated",5));
    ciuki_wh_put32(position,sizeof(position));
    ciuki_wh_put32(position+4,256); ciuki_wh_put32(position+8,128);
    ciuki_wh_put32(position+12,512); ciuki_wh_put32(position+16,512); ciuki_wh_put32(position+20,SW_SHOW);
    memcpy(position+24,"main",5);
    assert(command(a,HELP_SETWINPOS,0,"fixture.hlp",position,sizeof(position)));
    assert(positions==1 && last_origin.x==320 && last_origin.y==100 && last_size.cx==640 && last_size.cy==400);
    ciuki_wh_put32(position+12,0); assert(!command(a,HELP_SETWINPOS,0,"fixture.hlp",position,sizeof(position)));
    assert(command(a,HELP_SETPOPUP_POS,((uint32_t)90<<16)|500,NULL,NULL,0));
    assert(command(a,HELP_CONTEXTPOPUP,42,"fixture.hlp",NULL,0));
    assert(popups==1 && last_origin.x==300 && last_origin.y==90);
    assert(command(a,HELP_KEY,0,"fixture.hlp","Alpha",6)); assert(last_context==1234);
    ciuki_wh_put32(multi,sizeof(multi)); multi[4]='A'; memcpy(multi+5,"Alpha",6);
    assert(command(a,HELP_MULTIKEY,0,"fixture.hlp",multi,sizeof(multi)));
    assert(!command(a,HELP_KEY,0,"fixture.hlp","Absent",7));
    assert(command(a,HELP_FINDER,0,"fixture.hlp",NULL,0)); assert(indices==1);
    assert(!command(a,HELP_FINDER,0,"absent.hlp",NULL,0)); assert(indices==1);
    assert(!command(a,HELP_HELPONHELP,0,NULL,NULL,0));
    topic.offset=987;
    assert(command(a,HELP_SETCONTENTS,42,"fixture.hlp",NULL,0) && document.contents_start==987);
    assert(!command(a,0xffff,0,"fixture.hlp",NULL,0));
    assert(command(b,HELP_CONTENTS,0,"fixture.hlp",NULL,0));
    assert(command(a,HELP_QUIT,0,NULL,NULL,0) && !exits);
    assert(command(b,HELP_QUIT,0,NULL,NULL,0) && exits==1);
    assert(!WINHELP_RemoteCommand(a,&copy));
    ciuki_wh_put16(bad,sizeof(bad)); ciuki_wh_put16(bad+12,1);
    assert(!ciuki_wh_decode(bad,sizeof(bad),&decoded));
    for (size_t n=0;n<CIUKI_WINHELP_HEADER;n++) assert(!ciuki_wh_decode(bad,n,&decoded));
    assert(!refs);
    puts("PASS Wine WinHelp copied commands, production macro lexer/dispatch, 1024-unit placement, popups, keyword tables, client lifetime and malformed envelopes");
    fflush(stdout);
    return 0;
}
