/* Production ChangeDisplaySettingsA and USER lease handling. Only window
 * allocation and the desktop message boundary are host fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../sdk/win32/user32/internal.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void *query_pointer;
static DWORD query_address(void *p) { query_pointer=p; return 1; }
#undef U32_PTR
#define U32_PTR(p) query_address(p)
#include "../../sdk/win32/user32/display.c"

struct u32_window u32_windows[U32_WINDOWS];
UINT u32_window_end = U32_WINDOWS; /* fx-scperf round 2: slots filled directly, scanned whole */
/* fx-hlfps: no handle index here (u32_window is the fixture's): every slot
 * below the end counts as used and the table never changes its serial. */
uint32_t u32_window_live[U32_WINDOWS / 32] = {[0 ... U32_WINDOWS / 32 - 1] = 0xffffffffu};
UINT u32_window_serial = 1;
BOOL u32_exiting;
UINT u32_screen_w=1024,u32_screen_h=768;
static unsigned locks;
/* The production foreground (input.c u32_foreground): display.c compose_peer reads it since fx-ddrawtop. */
HWND u32_foreground;
#define foreground u32_foreground
static DWORD last_error=31;
/* No deferred-output queue in this synchronous fixture; use display.c's sink. */
BOOL u32_defer_line(const char *line) { (void)line; return 0; }
void u32_lock(void) { locks++; }
void u32_unlock(int *p) { (void)p; assert(locks); locks--; }
DWORD u32_tid(void) { return 1; }
struct u32_window *u32_window(HWND h) {
    for (unsigned i=0;h && i<2;i++) if (h==u32_windows[i].handle) return &u32_windows[i];
    return 0;
}
struct u32_window *u32_root(struct u32_window *w) { return w; }
BOOL u32_dialog_modal(struct u32_window *w) { return w && w->modal_prompt; }
void u32_frame(DWORD s,DWORD e,int *x,int *y) { (void)s;(void)e;*x=*y=0; }
POINT u32_origin(struct u32_window *w) { (void)w; return (POINT){0}; }
void u32_geometry_touch(void) {} /* fx-xprocwin (runtime.c): no window server here */
UINT u32_geometry_lazy; /* fx-xprocwin: desktop.c's desktop-event depth */
BOOL W32API IsWindow(HWND h) { return u32_window(h)!=0; }
/* fx-fixa: display.c's records carry now_ms and its lease release first
 * drops the resident VRAM surfaces of fx-hlaccel (release_window ->
 * resident_windows_drop). This fixture binds no GDI engine, as USER before
 * u32_set_gdi (runtime.c: u32_gdi is NULL), so the resident primary
 * never qualifies (display.c checks u32_gdi first), no window surface is
 * made resident and nothing reaches the surface hook or the heap. */
static DWORD ticks;
DWORD u32_ticks(void) { return ticks+=10; }
/* fx-modeseam: USER's display-call records read the tick count, and a real
 * mode change broadcasts WM_DISPLAYCHANGE; no other window listens here. */
DWORD W32API GetTickCount(void) { return ticks; }
BOOL W32API SendNotifyMessageA(HWND h,UINT m,WPARAM w,LPARAM l) { (void)h;(void)m;(void)w;(void)l; return 1; }
const struct u32_gdi *u32_gdi;
/* (fx-bciwc, base repair: the merge of upd13m left this fixture with two
 * definitions of u32_gdi_resident_surface and u32_free; the ones below,
 * fx-savprobe's, are kept.) */
BOOL W32API IsWindowVisible(HWND h) { (void)h; return 0; /* hidden carrier */ }
BOOL W32API IsIconic(HWND h) { (void)h; return 0; }
BOOL W32API IsRectEmpty(const RECT *r) { return r->right<=r->left || r->bottom<=r->top; }
BOOL W32API OffsetRect(RECT *r,int x,int y) { r->left+=x;r->right+=x;r->top+=y;r->bottom+=y;return 1; }
BOOL W32API IntersectRect(RECT *r,const RECT *a,const RECT *b)
{
    *r=(RECT){a->left>b->left ? a->left : b->left,a->top>b->top ? a->top : b->top,
        a->right<b->right ? a->right : b->right,a->bottom<b->bottom ? a->bottom : b->bottom};
    return !IsRectEmpty(r);
}
/* fx-gamemenus: u32_display_cache's placement pass (lease exposure) and the
 * presenter's damage merge, as user32 windows.c implements them. */
BOOL W32API EqualRect(const RECT *a,const RECT *b)
{
    return a->left==b->left && a->top==b->top && a->right==b->right && a->bottom==b->bottom;
}
BOOL W32API UnionRect(RECT *r,const RECT *a,const RECT *b)
{
    if (IsRectEmpty(a)) { *r=*b; return !IsRectEmpty(b); }
    if (IsRectEmpty(b)) { *r=*a; return 1; }
    *r=(RECT){a->left<b->left ? a->left : b->left,a->top<b->top ? a->top : b->top,
        a->right>b->right ? a->right : b->right,a->bottom>b->bottom ? a->bottom : b->bottom};
    return 1;
}
HWND W32API GetForegroundWindow(void) { return foreground; }
BOOL W32API SetForegroundWindow(HWND h) { if (!IsWindow(h)) return 0; foreground=h; return 1; }
HWND W32API CreateWindowExA(DWORD ex,const char *cls,const char *title,DWORD style,
    int x,int y,int w,int h,HWND parent,HANDLE menu,HINSTANCE inst,void *param)
{
    (void)title;(void)menu;(void)inst;(void)param;
    assert(!strcmp(cls,"STATIC") && (style&WS_POPUP) && !parent && !u32_windows[0].handle);
    u32_windows[0]=(struct u32_window){.handle=(HWND)(uintptr_t)7,.tid=1,.wire=1,.generation=1,
        .style=style,.exstyle=ex,.rect={x,y,x+w,y+h}};
    return u32_windows[0].handle;
}
BOOL W32API DestroyWindow(HWND h) {
    struct u32_window *w=u32_window(h); assert(w && !w->lease.active);
    memset(w,0,sizeof(*w)); if (foreground==h) foreground=0; return 1;
}
BOOL u32_destroy(struct u32_window *w,UINT mode) { assert(mode==U32_TEARDOWN); return DestroyWindow(w->handle); }
/* fx-savprobe: display.c's resident windows (fx-hlaccel) reference the GDI
 * bridge; this fixture has no resident GDI surface (u32_gdi NULL: the
 * resident paths return before any call), so the owner test links again. */
const struct u32_gdi *u32_gdi;
BOOL u32_gdi_resident_surface(const struct u32_surface *s,u32_resident_call call,void *opaque)
{ (void)s;(void)call;(void)opaque; return 0; }
void u32_free(void *p) { free(p); }
/* fx-q3scanout: fx-hlblack's resident recovery (display.c resident_abandon)
 * added two more references, which left the owner test unlinked on
 * wt/upd13g. Unreachable here for the same reason (u32_gdi NULL). */
void u32_dcs_retarget(struct u32_window *root) { (void)root; assert(!"no primary surface here"); }
BOOL W32API RedrawWindow(HWND h,const RECT *r,HRGN region,UINT flags)
{ (void)h;(void)r;(void)region;(void)flags; assert(!"no resident surface here"); return 0; }
/* upd13g integration: fx-hlblack2's resident_abandon also adds whole-window
 * damage; unreachable here for the same reason. */
void u32_region_add(struct u32_region *region,RECT r) { (void)region;(void)r; assert(!"no resident surface here"); }
/* fx-hltrain round 2: display.c's uncovered() (windows above a GDI window); no GDI window draws here. */
void u32_region_sub(struct u32_region *region,RECT r) { (void)region;(void)r; assert(!"no GDI drawing here"); }
/* Lease-only windows are hidden to USER and have no GDI surface. The
 * display handoff/placement code links these paint boundaries, but neither
 * may run in this fixture; keep a future scope change visible as a failure. */
BOOL u32_paint_tree_ready(struct u32_window *w,DWORD now)
{ (void)w;(void)now; assert(!"no GDI painting here"); return 0; }
void u32_paint_page_begin(struct u32_window *w)
{ (void)w; assert(!"no visible painted window here"); }
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD error) { last_error=error; }
int wsprintfA(char *out,const char *format,...)
{
    va_list ap; va_start(ap,format);
    int n=vsnprintf(out,240,format,ap); va_end(ap);
    assert(n>0 && n<240); return n;
}
static DWORD gate(DWORD call,DWORD op,DWORD address,DWORD unused)
{
    /* fx-modeseam round 3: USER also reads the registry (desktop) mode
     * (CIUKI_DISPLAY_REGISTRY_QUERY), as gl_lease_patterns_test.c's gate does;
     * the registry mode is this desktop. */
    assert(call==CIUKI_SYS_DISPLAY && (op==CIUKI_DISPLAY_QUERY || op==CIUKI_DISPLAY_REGISTRY_QUERY) &&
           address==1 && !unused);
    struct ciuki_display_info *d=query_pointer;
    d->width=1024;d->height=768;d->bpp=32;d->mode_count=1;
    d->modes[0].width=640;d->modes[0].height=480;d->modes[0].bpp=16;
    return 0;
}
struct u32_backend u32_backend={.gate=gate};
extern int owner_mode_request(unsigned,uint32_t *);
static unsigned registry_restores;
BOOL u32_wire(struct u32_window *w,UINT operation,const void *payload,UINT bytes,int reply)
{
    assert(operation==DESK_V3_LEASE && bytes==16 && reply==-1);
    const uint8_t *p=payload;
    unsigned acquire=desk_get32(p);
    if (acquire==DESK_V3_LEASE_BORROW) { assert(w!=u32_windows && u32_windows[0].lease.active); return 1; }
    assert(w==u32_windows);
    /* CDS(NULL) now uses the explicit, immediate registry restore action.
     * Exercise the real framebuffer revoke, with a cleared lease reply. */
    if (acquire==DESK_V3_LEASE_RESTORE) {
        assert(w->lease.active && !desk_get32(p+4) && !desk_get32(p+8) && !desk_get32(p+12));
        registry_restores++;
        acquire=0;
    }
    /* The SDK reply gained a word; copy only from a complete reply-sized
     * fixture, including zeroed fields the mode bridge does not supply. */
    uint32_t tuple[sizeof(w->lease)/sizeof(uint32_t)]={0};
    _Static_assert(sizeof(tuple)==sizeof(w->lease),"lease tuple size");
    if (acquire) assert(acquire==DESK_V3_LEASE_CARRIER && desk_get32(p+4)==640 && desk_get32(p+8)==480 && desk_get32(p+12)==16);
    if (acquire && !desk_v3_lease_carrier_valid(u32_style(w),!!u32_wire_owner(w))) {
        SetLastError(87); return 0;
    }
    if (owner_mode_request(acquire,tuple)) return 0;
    memcpy(&w->lease,tuple,sizeof(w->lease));
    return 1;
}
void owner_mode_cds(void)
{
    unsigned restores_before=registry_restores;
    HWND game=(HWND)(uintptr_t)9;
    u32_windows[1]=(struct u32_window){.handle=game,.tid=1,.wire=2,.generation=1,
        .style=WS_POPUP|WS_VISIBLE,.rect={0,0,640,480}};
    foreground=game;
    uint8_t dm[156]={0};
    w32_put16(dm+36,sizeof(dm)); w32_put32(dm+40,0x1c0000);
    w32_put32(dm+104,16); w32_put32(dm+108,640); w32_put32(dm+112,480);
    assert(ChangeDisplaySettingsA(dm,4 /* CDS_FULLSCREEN */)==0);
    assert(u32_windows[0].lease.active && u32_windows[0].lease.width==640 && u32_windows[0].lease.height==480);
    assert((u32_style(u32_windows)&(3u|DESK_V3_NOTASK))==(DESK_V3_POPUP|DESK_V3_NOTASK));
    struct dd_lease lease={0};
    assert(SetForegroundWindow(game) && !w32_user_display_lease((uintptr_t)game,640,480,16,&lease));
    assert(lease.active && lease.token==u32_windows[0].lease.token && lease.pitch==1280);
    assert(ChangeDisplaySettingsA(0,0)==0 && !u32_windows[0].handle && !locks);
    assert(registry_restores==restores_before+1);
    w32_user_display_poll((uintptr_t)game,&lease); assert(!lease.active);
    assert(DestroyWindow(game));
    puts("fx-q3lease render3d CDS: production captionless tool style admitted, RGB565 grant/drawable alias/restoration PASS");
}
