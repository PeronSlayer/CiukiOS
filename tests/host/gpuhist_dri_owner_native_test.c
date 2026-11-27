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
#include "dri_physical.h"
static struct xddx port;
static struct xddx *saved;
static struct gpuhist_s3v_native s3v;
static struct gpuhist_trident_native trident;
static unsigned char *borrowed;
static unsigned baseline, extension_closes;
static ScrnInfoRec scrn;
static unsigned attempts, allocations, fail_at;
static bool s3, attached, mutate;
extern void gpuhist_owner_native_oom(void);
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (mutate) {
        mutate=false;
        if (s3) { memset(&s3v.config,0,sizeof(s3v.config)); memset(&s3v.layout,0,sizeof(s3v.layout)); }
        else memset(&trident.config,0,sizeof(trident.config));
        assert((s3 ? gpuhist_s3v_native_detach(&s3v) : gpuhist_trident_native_detach(&trident)) == -16);
    }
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
static int extension_request(ClientPtr client) { (void)client; return Success; }
static void extension_close(ExtensionEntry *entry) { (void)entry; ++extension_closes; }
int gpuhist_owner_native_attach(struct dri1_server *server, struct gpuhist_dri_transport *transport)
{
    assert(!attached && !allocations && !s3v.port && !trident.port);
    attached=true;
    saved=xddx_current;
    port=(struct xddx){.sv=&services, .state=XDDX_ACTIVE, .alloc_owner=2};
    xddx_current=&port; serverGeneration++;
    s3=!strcmp(server->config.driver, "s3v");
    ScreenPtr screen=&port.screens[0].screen;
    screen->myNum=0; screen->width=screen->height=64;
    scrn=(ScrnInfoRec){.scrnIndex=0, .pScreen=screen, .depth=16, .bitsPerPixel=16,
        .virtualX=64, .virtualY=64, .displayWidth=64, .videoRam=4096};
    port.current=&port.screens[0]; port.current->open=true; port.current->scrn=&scrn;
    xf86Screens[0]=&scrn; screenInfo.screens[0]=screen; screenInfo.numScreens=1;
    unsigned failure=fail_at; fail_at=0;
    borrowed=xddx_alloc(64,0); assert(borrowed); memset(borrowed,0xd9,64);
    assert(AddExtension("Retained-owner-fixture",0,0,extension_request,extension_request,
        extension_close,StandardMinorOpcode));
    scrn.driverPrivate=borrowed;
    baseline=allocations; extension_closes=0; fail_at=failure; attempts=0;
    struct gpuhist_dri_screen_config config={.port=&port, .scrn=&scrn,
        .device=s3 ? 0x5631 : 0x9910, .bus=1};
    if (s3) {
        s3v.config=config;
        s3v.layout=(struct gpuhist_s3v_layout){8192,16384,24576,1024*1024};
    } else trident.config=config;
    /* Wrong scope, screen, existing GLX records and recursive attach refuse
     * before any original native allocation or replacement. */
    struct gpuhist_dri_screen_config *input=s3 ? &s3v.config : &trident.config;
    bool (*matches)(void *, struct xddx *, unsigned, unsigned, unsigned, unsigned) =
        s3 ? gpuhist_s3v_native_matches : gpuhist_trident_native_matches;
    void *native=s3 ? (void *)&s3v : (void *)&trident;
    assert(matches(native,&port,config.device,1,0,0));
    assert(!matches(NULL,&port,config.device,1,0,0));
    assert(!matches(native,NULL,config.device,1,0,0));
    assert(!matches(native,&port,config.device+1,1,0,0));
    assert(!matches(native,&port,config.device,2,0,0));
    assert(!matches(native,&port,config.device,1,1,0));
    assert(!matches(native,&port,config.device,1,0,1));
    port.current->open=false;
    assert(!matches(native,&port,config.device,1,0,0));
    port.current->open=true;
    port.fault="physical-preflight";
    assert(!matches(native,&port,config.device,1,0,0));
    port.fault=NULL;
    input->scrn=NULL;
    assert(!matches(native,&port,config.device,1,0,0));
    assert((s3 ? gpuhist_s3v_native_attach(&s3v,server,transport) :
        gpuhist_trident_native_attach(&trident,server,transport)) == -13);
    input->scrn=&scrn;
    port.glx[0].pending=1;
    assert((s3 ? gpuhist_s3v_native_attach(&s3v,server,transport) :
        gpuhist_trident_native_attach(&trident,server,transport)) < 0);
    port.glx[0].pending=0;
    port.historical_dri_backend=&port; /* foreign owner: no dereference or replacement */
    assert((s3 ? gpuhist_s3v_native_attach(&s3v,server,transport) :
        gpuhist_trident_native_attach(&trident,server,transport)) == -16);
    port.historical_dri_backend=NULL;
    assert(allocations == baseline && !attempts && port.alloc_owner == 2);
    mutate=true;
    int e=s3 ? gpuhist_s3v_native_attach(&s3v,server,transport) :
        gpuhist_trident_native_attach(&trident,server,transport);
    if (s3 ? s3v.port != NULL : trident.port != NULL)
        assert(!matches(native,&port,config.device,1,0,0));
    mutate=false;
    assert(port.alloc_owner == 2 && !extension_closes && CheckExtension("Retained-owner-fixture"));
    assert((s3 ? gpuhist_s3v_native_attach(&s3v,server,transport) :
        gpuhist_trident_native_attach(&trident,server,transport)) < 0);
    return e;
}
int gpuhist_owner_native_detach(void)
{
    assert(attached && xddx_current == &port);
    unsigned long generation=serverGeneration;
    if (s3 ? s3v.port != NULL : trident.port != NULL) {
        ++serverGeneration;
        assert((s3 ? gpuhist_s3v_native_detach(&s3v) : gpuhist_trident_native_detach(&trident)) == -13);
        serverGeneration=generation;
    }
    int e=s3 ? gpuhist_s3v_native_detach(&s3v) : gpuhist_trident_native_detach(&trident);
    if (e) return e;
    assert(port.alloc_owner == 2 && port.current == &port.screens[0] && port.current->open);
    assert(!extension_closes && CheckExtension("Retained-owner-fixture") && scrn.driverPrivate == borrowed);
    for (unsigned i=0; i<64; ++i) assert(borrowed[i] == 0xd9);
    xddx_extensions_close(); assert(extension_closes == 1);
    xfree(borrowed); borrowed=NULL;
    xddx_free_all();
    assert(!allocations);
    xf86Screens[0]=NULL; screenInfo.screens[0]=NULL; screenInfo.numScreens=0;
    xddx_current=saved; saved=NULL; attached=false;
    assert(!(s3 ? gpuhist_s3v_native_detach(&s3v) : gpuhist_trident_native_detach(&trident)));
    return 0;
}
