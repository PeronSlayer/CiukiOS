/* Original DRI module: creation cannot leak an unregistered context.
 * SPDX-License-Identifier: MIT */
#include "../../src/kernel/drivers/video/xddx/dri.c"
#include "xddx_glx_dri.h"
#include "../../sdk/mesa/drivers/i810/glx_wire.h"
#include <assert.h>
#include <stdio.h>
static DRIScreenPrivRec screen_private;
static unsigned handles, deleted;
static unsigned live, attempts, fail_at;
static WindowRec window;
static unsigned draw_handles;
static unsigned fillers_deleted;
static int delete_filler(pointer value, XID id)
{ assert(value == &fillers_deleted && id); fillers_deleted++; return Success; }
static ClientRec client;
ClientPtr serverClient = &client;
int drmCreateDrawable(int fd, drm_drawable_t *out) { assert(fd == 32); draw_handles++; *out = 9; return 0; }
int drmDestroyDrawable(int fd, drm_drawable_t handle) { assert(fd == 32 && handle == 9 && draw_handles); draw_handles--; return 0; }
int drmUpdateDrawableInfo(int fd, drm_drawable_t handle, drm_drawable_info_type_t type, unsigned num, void *data)
{ (void)type; (void)num; (void)data; assert(fd == 32 && handle == 9); return 0; }
int drmCreateContext(int fd, drm_context_t *out) { assert(fd == 32); handles++; *out = 7; return 0; }
int drmDestroyContext(int fd, drm_context_t handle) { assert(fd == 32 && handle == 7 && handles); handles--; return 0; }
int drmAddContextTag(int fd, drm_context_t handle, void *tag) { assert(fd == 32 && handle == 7 && tag); return 0; }
int drmDelContextTag(int fd, drm_context_t handle) { assert(fd == 32 && handle == 7); return 0; }
int drmSetContextFlags(int fd, drm_context_t handle, drm_context_tFlags flags)
{ (void)fd; (void)handle; (void)flags; return 0; }
static void destroyed(ScreenPtr s, drm_context_t hw, DRIContextType store)
{ assert(s && hw == 7 && store); deleted++; }

static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++attempts == fail_at) return NULL; void *p = calloc(1,bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc=allocate,.free=release};
int main(void)
{
    struct xddx port = {.sv=&services}; xddx_current = &port;
    serverGeneration=1;
    ScreenPtr screen = &port.screens[0].screen;
    VisualRec visual = {.vid=42}; ClientRec remote = {.index=1};
    assert(InitClientResources(&remote));
    DRIInfoRec info = {.contextSize=16,.DestroyContext=destroyed};
    screen_private.drmFD=32; screen_private.pDriverInfo=&info;
    DRIContextPrivResType=CreateNewResourceType(DRIContextPrivDelete);
    DRIDrawablePrivResType=CreateNewResourceType(DRIDrawablePrivDelete);
    assert(DRIContextPrivResType && DRIDrawablePrivResType);
    assert(dixSetPrivate(&screen->devPrivates,DRIScreenPrivKey,&screen_private));
    static RegDataRec empty;
    window.drawable=(DrawableRec){.id=FakeClientID(1),.type=DRAWABLE_WINDOW,.pScreen=screen};
    window.clipList.data=&empty; WindowTable[0]=&window;
    assert(xddx_legacy_window_init(&window));
    assert(dixSetPrivate(&window.devPrivates,DRIWindowPrivKey,NULL));
    WindowPtr found=NULL;
    assert(dixLookupWindow(&found,window.drawable.id,serverClient,DixGetAttrAccess)==Success && found==&window);
    unsigned baseline=live; drm_context_t hw=0; drm_drawable_t draw=0;
    /* The failing allocation is real AddResource, after the DRI private. */
    fail_at=attempts+2;
    assert(!DRICreateContext(screen,&visual,FakeClientID(0),&hw));
    assert(!handles && deleted==1 && live==baseline);
    fail_at=attempts+2;
    assert(!DRICreateDrawable(screen,serverClient,&window.drawable,&draw));
    assert(!draw_handles && !screen_private.nrWindows &&
        !dixLookupPrivate(&window.devPrivates,DRIWindowPrivKey) && live==baseline);
    fail_at=0;
    /* Exhaust the actual shared table, then take both production DRI
     * failure paths: AddResource consumes each new private exactly once. */
    RESTYPE filler_type=CreateNewResourceType(delete_filler);
    XID fillers[4096];
    assert(filler_type);
    for (unsigned i=0;i<4096;i++) {
        fillers[i]=FakeClientID(0);
        assert(AddResource(fillers[i],filler_type,&fillers_deleted));
    }
    unsigned full_live=live;
    assert(!DRICreateContext(screen,&visual,FakeClientID(0),&hw));
    assert(!handles && deleted==2 && live==full_live);
    assert(!DRICreateDrawable(screen,serverClient,&window.drawable,&draw));
    assert(!draw_handles && !screen_private.nrWindows &&
        !dixLookupPrivate(&window.devPrivates,DRIWindowPrivKey) && live==full_live);
    for (unsigned i=0;i<4096;i++) FreeResourceByType(fillers[i],filler_type,FALSE);
    assert(fillers_deleted==4096 && live==baseline);
    assert(DRICreateDrawable(screen,serverClient,&window.drawable,&draw));
    assert(screen_private.nrWindows==1 && draw_handles==1);
    assert(DRIDestroyDrawable(screen,serverClient,&window.drawable));
    assert(!screen_private.nrWindows && !draw_handles &&
        !dixLookupPrivate(&window.devPrivates,DRIWindowPrivKey) && live==baseline);
    /* A wrong-screen EXIT must leave the authenticated connection and all
     * of its resources intact. No lifecycle/lookup mock. */
    const void *identity=&baseline;
    struct cm_i810_glx_wire request={.version=CM_I810_GLX_VERSION,.op=CM_GLX_HELLO};
    assert(xddx_glx_remote_request(screen,identity,&request,sizeof(request))==-ENODEV);
    screen_private.directRenderingSupport=TRUE;
    visual=(VisualRec){.vid=42}; screen->visuals=&visual; screen->numVisuals=1;
    __GLXvisualConfig config={.vid=42,.rgba=TRUE,.bufferSize=16,.depthSize=16,.doubleBuffer=TRUE};
    port.glx[0]=(xddx_glx_screen){.pGlxVisual=&config,.numVisuals=1,.generation=1};
    assert(!xddx_glx_remote_request(screen,identity,&request,sizeof(request)));
    request.op=CM_GLX_CONTEXT; request.format=1;
    assert(!xddx_glx_remote_request(screen,identity,&request,sizeof(request)));
    request.op=CM_GLX_DRAWABLE; request.width=request.height=64;
    assert(!xddx_glx_remote_request(screen,identity,&request,sizeof(request)) && screen_private.nrWindows==1);
    port.screens[1].screen.myNum=1; request.op=CM_GLX_EXIT;
    unsigned connected_live=live;
    assert(xddx_glx_remote_request(&port.screens[1].screen,identity,&request,sizeof(request))==-EACCES);
    assert(port.glx_remotes && port.glx[0].contexts && port.glx[0].drawables &&
        screen_private.nrWindows==1 && handles==1 && draw_handles==1 && live==connected_live);
    assert(!xddx_glx_remote_request(screen,identity,&request,sizeof(request)));
    assert(!port.glx_remotes && !port.glx[0].contexts && !port.glx[0].drawables &&
        !screen_private.nrWindows && !handles && !draw_handles && live==baseline);
    /* Client-exit destruction uses the same server lookup, including while closing. */
    assert(DRICreateDrawable(screen,&remote,&window.drawable,&draw));
    FreeClientResources(&remote);
    assert(!screen_private.nrWindows && !draw_handles &&
        !dixLookupPrivate(&window.devPrivates,DRIWindowPrivKey) && live==baseline);
    xddx_legacy_window_fini(&window);
    dixFreePrivates(window.devPrivates); window.devPrivates=NULL;
    dixFreePrivates(screen->devPrivates); screen->devPrivates=NULL;
    xddx_legacy_reset(); xddx_resources_reset(); dixResetPrivates();
    assert(!port.blocks && !live && !handles && !draw_handles);
    puts("PASS R9 production DRI/DIX: registration failures consume once; destroy/exit release every window private and hardware handle");
}
