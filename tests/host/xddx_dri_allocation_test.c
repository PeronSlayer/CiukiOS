/* Original DRI module: creation cannot leak an unregistered context.
 * SPDX-License-Identifier: MIT */
#include "../../src/kernel/drivers/video/xddx/dri.c"
#include <assert.h>
#include <stdio.h>
struct xddx *xddx_current;
int xf86LoadKernelModule(const char *name) { (void)name; return 0; }
static DRIScreenPrivRec screen_private;
static unsigned allocated, handles, deleted;
static int fail_alloc, fail_resource;
static void *registered;
static WindowRec window;
static void *window_private;
static unsigned draw_handles;
static ClientRec client;
ClientPtr serverClient = &client;
WindowPtr WindowTable[MAXSCREENS];
void *dixLookupPrivate(PrivateRec **table, const DevPrivateKey key)
{ (void)table; if (key == DRIWindowPrivKey) return window_private; assert(key == DRIScreenPrivKey); return &screen_private; }
int dixSetPrivate(PrivateRec **table, const DevPrivateKey key, pointer value)
{ (void)table; assert(key == DRIWindowPrivKey); window_private = value; return TRUE; }
int dixLookupWindow(WindowPtr *out, XID id, ClientPtr who, Mask access)
{ (void)access; assert(who == serverClient && id == window.drawable.id); *out = &window; return Success; }
int TraverseTree(WindowPtr w, int (*fn)(WindowPtr, pointer), pointer data)
{ (void)w; (void)fn; (void)data; return 0; }
int WalkTree(ScreenPtr s, int (*fn)(WindowPtr, pointer), pointer data)
{ (void)s; (void)fn; (void)data; return 0; }
XID FakeClientID(int index) { assert(!index); return 13; }
int drmCreateDrawable(int fd, drm_drawable_t *out) { assert(fd == 32); draw_handles++; *out = 9; return 0; }
int drmDestroyDrawable(int fd, drm_drawable_t handle) { assert(fd == 32 && handle == 9 && draw_handles); draw_handles--; return 0; }
int drmUpdateDrawableInfo(int fd, drm_drawable_t handle, drm_drawable_info_type_t type, unsigned num, void *data)
{ (void)type; (void)num; (void)data; assert(fd == 32 && handle == 9); return 0; }
void *xddx_alloc(unsigned long bytes, int zero)
{ (void)zero; if (fail_alloc) return NULL; void *p = calloc(1, bytes); if (p) allocated++; return p; }
void xddx_free(void *p) { if (p) { assert(allocated); allocated--; free(p); } }
int drmCreateContext(int fd, drm_context_t *out) { assert(fd == 32); handles++; *out = 7; return 0; }
int drmDestroyContext(int fd, drm_context_t handle) { assert(fd == 32 && handle == 7 && handles); handles--; return 0; }
int drmAddContextTag(int fd, drm_context_t handle, void *tag) { assert(fd == 32 && handle == 7 && tag); return 0; }
int drmDelContextTag(int fd, drm_context_t handle) { assert(fd == 32 && handle == 7); return 0; }
int drmSetContextFlags(int fd, drm_context_t handle, drm_context_tFlags flags)
{ (void)fd; (void)handle; (void)flags; return 0; }
Bool AddResource(XID id, RESTYPE type, pointer p)
{ assert(((id == 12 && type == DRIContextPrivResType) || (id == 13 && type == DRIDrawablePrivResType)) && !registered);
  if (fail_resource) { if (type == DRIContextPrivResType) DRIContextPrivDelete(p, id);
      else DRIDrawablePrivDelete(p, id); return FALSE; } registered = p; return TRUE; }
void FreeResourceByType(XID id, RESTYPE type, Bool skip)
{ assert(!skip && registered); if (type == DRIContextPrivResType) { assert(id == 12); DRIContextPrivDelete(registered, id); }
  else { assert(id == 13 && type == DRIDrawablePrivResType); DRIDrawablePrivDelete(registered, id); } registered = NULL; }
pointer LookupClientResourceComplex(ClientPtr who, RESTYPE type, FindComplexResType fn, pointer data)
{ assert(who == serverClient && type == DRIDrawablePrivResType && registered); (void)fn(registered, 13, data); return NULL; }
void xf86VDrvMsgVerb(int screen, MessageType type, int verbosity, const char *format, va_list args)
{ (void)screen; (void)type; (void)verbosity; (void)format; (void)args; }
static void destroyed(ScreenPtr s, drm_context_t hw, DRIContextType store)
{ assert(s && hw == 7 && store); deleted++; }
int main(void)
{
    ScreenRec screen = {0}; VisualRec visual = {.vid = 42}; drm_context_t hw = 0;
    DRIInfoRec info = {.contextSize = 16, .DestroyContext = destroyed};
    DRIContextPrivResType = 11; DRIDrawablePrivResType = 12;
    static int window_key; DRIWindowPrivKey = &window_key;
    screen_private.drmFD = 32; screen_private.pDriverInfo = &info;
    fail_alloc = 1;
    assert(!DRICreateContextPrivFromHandle(&screen, 7, DRI_CONTEXT_RESERVED) && !allocated && !handles);
    assert(!DRICreateContext(&screen, &visual, 12, &hw) && !allocated && !handles && !registered);
    fail_alloc = 0; fail_resource = 1;
    assert(!DRICreateContext(&screen, &visual, 12, &hw) && !allocated && !handles && !registered && deleted == 1);
    fail_resource = 0;
    assert(DRICreateContext(&screen, &visual, 12, &hw) && allocated == 1 && handles == 1 && registered);
    assert(DRIDestroyContext(&screen, 12) && !allocated && !handles && !registered && deleted == 2);
    static RegDataRec empty;
    window.drawable = (DrawableRec){.id = 15, .type = DRAWABLE_WINDOW, .pScreen = &screen};
    window.clipList.data = &empty; WindowTable[0] = &window;
    drm_drawable_t draw = 0;
    fail_resource = 1;
    assert(!DRICreateDrawable(&screen, serverClient, &window.drawable, &draw) && !window_private &&
        !allocated && !draw_handles && !screen_private.nrWindows);
    fail_resource = 0;
    assert(DRICreateDrawable(&screen, serverClient, &window.drawable, &draw) && window_private &&
        allocated == 1 && draw_handles == 1 && screen_private.nrWindows == 1);
    assert(DRIDestroyDrawable(&screen, serverClient, &window.drawable) && !window_private &&
        !allocated && !draw_handles && !registered && !screen_private.nrWindows);
    puts("PASS R7 original DRI: allocation and registration failure return hardware contexts; normal destruction balances provider and records");
}
