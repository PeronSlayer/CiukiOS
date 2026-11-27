/* SPDX-License-Identifier: MIT -- production USER popup-position request on the native host. */
#include "../../../sdk/win32/user32/unicode.h"
#include "../../../apps/desktop/help_request.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern BOOL W32API WinHelpA(HWND,const char *,UINT,uintptr_t);
static DWORD last_error;
static unsigned calls;
static struct desk_help_request received;
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
BOOL W32API DestroyWindow(HWND h) { (void)h; assert(0); return 0; }
LRESULT W32API DefWindowProcA(HWND h,UINT m,WPARAM w,LPARAM l)
{ (void)h;(void)m;(void)w;(void)l;assert(0);return 0; }
void desk_put32(uint8_t *p,uint32_t v) { for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i)); }
uint32_t desk_get32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
void u32_lock(void) {}
void u32_unlock(int *unused) { (void)unused; }
BOOL u32_fail(DWORD error) { last_error=error; return 0; }
DWORD W32API GetLastError(void) { return last_error; }
struct u32_window *u32_window(HWND h) { (void)h; return 0; }
struct u32_window *u32_root(struct u32_window *w) { return w; }
int W32API GetDlgCtrlID(HWND h) { (void)h; return 0; }
/* fx-bc-acc1: HELP_CONTEXTMENU's menu; the authored PE requests HELP_CONTEXT only. */
HMENU W32API CreatePopupMenu(void) { return 0; }
BOOL W32API AppendMenuA(HMENU m,UINT f,uintptr_t id,const char *t) { (void)m; (void)f; (void)id; (void)t; return 0; }
BOOL W32API GetCursorPos(POINT *p) { (void)p; return 0; }
BOOL W32API TrackPopupMenu(HMENU m,UINT f,int x,int y,int r,HWND h,const RECT *rc) { (void)m; (void)f; (void)x; (void)y; (void)r; (void)h; (void)rc; return 0; }
BOOL W32API DestroyMenu(HMENU m) { (void)m; return 0; }
/* fx-winhelp: the Wine WinHelp viewer route probes for MS_WINHELP first; with
 * no GetWindowsDirectoryA in this model it returns before using the rest. */
HWND W32API FindWindowA(const char *c,const char *t) { (void)c; (void)t; return 0; }
BOOL W32API IsWindow(HWND h) { (void)h; assert(0); return 0; }
void *u32_alloc(DWORD n) { (void)n; assert(0); return 0; }
void u32_text_free(const void *p) { (void)p; assert(0); }
LRESULT W32API SendMessageTimeoutA(HWND h,UINT m,WPARAM w,LPARAM l,UINT f,UINT t,uintptr_t *r)
{ (void)h;(void)m;(void)w;(void)l;(void)f;(void)t;(void)r; assert(0); return 0; }
UINT u32_utf8(char *out,UINT capacity,const char *in)
{
    UINT n=w32_strlen(in); if (n>=capacity) return 0;
    w32_copy(out,in,n+1); return n;
}
static DWORD W32API full_path(const char *in,DWORD capacity,char *out,char **part)
{
    (void)part; UINT n=w32_strlen(in); if (n+3>capacity || in[0]!='/') return 0;
    out[0]='C'; out[1]=':'; w32_copy(out+2,in,n+1); return n+2;
}
static DWORD W32API attributes(const char *path) { return path[0]=='C' ? 0 : UINT32_MAX; }
void *u32_kernel(const char *name)
{
    return !w32_strcmp(name,"GetFullPathNameA") ? (void *)full_path :
           !w32_strcmp(name,"GetFileAttributesA") ? (void *)attributes : 0;
}
BOOL u32_wire(struct u32_window *w,UINT op,const void *data,UINT n,int fd)
{
    const uint8_t *bytes=data; assert(!w && op==DESK_LAUNCH && fd==-1 && n>=4);
    unsigned length=desk_get32(bytes); assert(length==n-4 && length<=160);
    char argument[161]; memcpy(argument,bytes+4,length); argument[length]=0;
    assert(desk_help_decode(argument,&received)); calls++; return 1;
}
int main(void)
{
    assert(WinHelpA(0,"/manual.hlp",DESK_WH_CONTEXTPOPUP,42));
    assert(calls==1 && received.context==42 && !received.query[0]);
    assert(WinHelpA(0,0,DESK_WH_SETPOPUP_POS,0xfff6001e));
    assert(calls==1); /* setting is local caller state */
    assert(!WinHelpA((HWND)(uintptr_t)123,0,DESK_WH_SETPOPUP_POS,0));
    assert(last_error==1400);
    assert(WinHelpA(0,"/manual.hlp",DESK_WH_CONTEXTPOPUP,43));
    assert(calls==2 && received.context==43 && !strcmp(received.query,"@FFF6001E"));
    assert(WinHelpA(0,"/manual.hlp",DESK_WH_CONTEXT,44));
    assert(calls==3 && received.context==44 && !received.query[0]);
    assert(WinHelpA(0,0,DESK_WH_SETPOPUP_POS,0));
    assert(WinHelpA(0,"/manual.hlp",DESK_WH_CONTEXTPOPUP,45));
    assert(!strcmp(received.query,"@00000000"));
    puts("PASS Y03: production USER caller popup position, signed screen coordinates, invalid HWND, origin and non-popup isolation");
    return 0;
}
