/* SPDX-License-Identifier: MIT
 * The original native DDX/server half of the owner transaction fixture.
 * Separate from the old kernel DRM type vocabulary, just as in production. */
#define _XF86DRI_SERVER_
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_ddx.h"
#include "trident_ddx.h"
#include "dristruct.h"
#include "dri_transport.h"
#include "dri_protocol.h"
static struct xddx port;
static struct xddx *saved;
static struct gpuhist_dri_backend backend;
static struct gpuhist_s3v_ddx s3v;
static struct gpuhist_trident_ddx trident;
static ScrnInfoRec scrn;
static unsigned attempts, allocations, fail_at;
static bool s3, attached;
extern void gpuhist_owner_native_oom(void);
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (++attempts == fail_at) { gpuhist_owner_native_oom(); return NULL; }
    void *p = calloc(1, bytes);
    if (p) ++allocations;
    return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(p && allocations); --allocations; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 1; }
static const struct xddx_services services = {.alloc=allocate, .free=release, .now_us=now};
unsigned gpuhist_owner_private_offset(void) { return sizeof(XF86DRISAREARec); }
void gpuhist_owner_native_failure(unsigned index) { fail_at=index; }
unsigned gpuhist_owner_native_attempts(void) { return attempts; }
unsigned gpuhist_owner_native_allocations(void) { return allocations; }
int gpuhist_owner_native_attach(struct dri1_server *server, struct gpuhist_dri_transport *transport)
{
    assert(!attached && !allocations && !backend.server);
    attached=true; attempts=0;
    saved=xddx_current;
    port=(struct xddx){.sv=&services}; xddx_current=&port; serverGeneration++;
    s3=!strcmp(server->config.driver, "s3v");
    if (!gpuhist_dri_backend_bind(&backend, server, gpuhist_dri_transport_caller, transport)) return -13;
    ScreenPtr screen=&port.screens[0].screen;
    screen->myNum=0; screen->width=screen->height=64;
    scrn=(ScrnInfoRec){.scrnIndex=0, .pScreen=screen, .depth=16, .bitsPerPixel=16,
        .virtualX=64, .virtualY=64, .displayWidth=64, .videoRam=4096};
    xf86Screens[0]=&scrn; screenInfo.screens[0]=screen; screenInfo.numScreens=1;
    if (s3) {
        const struct gpuhist_s3v_layout layout={8192, 16384, 24576, 1024*1024};
        if (!gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout)) return -13;
    } else if (!gpuhist_trident_ddx_bind(&trident, &backend, &scrn, 0x9910, 1, 0, 0)) return -13;
    int major=0, minor=0;
    if (!gpuhist_driModuleData.setup(NULL, NULL, &major, &minor)) return -13;
    port.alloc_owner=1;
    Bool initialized=s3 ? gpuhist_S3VDRIScreenInit(screen) : gpuhist_TRIDENTDRIScreenInit(screen);
    Bool finished=initialized && (s3 ? gpuhist_S3VDRIFinishScreenInit(screen) :
        gpuhist_TRIDENTDRIFinishScreenInit(screen));
    return finished ? 0 : -12;
}
int gpuhist_owner_native_detach(void)
{
    assert(attached && xddx_current == &port);
    ScreenPtr screen=&port.screens[0].screen;
    if (s3 && s3v.backend) {
        gpuhist_S3VDRICloseScreen(screen);
        if (s3v.pDRIInfo || !gpuhist_s3v_ddx_unbind(&s3v)) return -16;
    } else if (!s3 && trident.backend) {
        gpuhist_TRIDENTDRICloseScreen(screen);
        if (trident.pDRIInfo || !gpuhist_trident_ddx_unbind(&trident)) return -16;
    }
    xddx_extensions_close();
    if (backend.server && !gpuhist_dri_backend_unbind(&backend)) return -16;
    xddx_free_all();
    assert(!allocations);
    xf86Screens[0]=NULL; screenInfo.screens[0]=NULL; screenInfo.numScreens=0;
    xddx_current=saved; saved=NULL; attached=false;
    return 0;
}
