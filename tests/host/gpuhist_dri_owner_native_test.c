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
#include "xf86fbman.h"
static struct xddx port;
static struct xddx *saved;
static struct gpuhist_s3v_native *s3v;
static struct gpuhist_trident_native *trident;
static unsigned char *borrowed;
static unsigned baseline, extension_closes;
static ScrnInfoRec scrn;
static unsigned attempts, allocations, fail_at;
static bool s3, attached, mutate;
static bool probe_framebuffer_hold;
static unsigned trident_bpp=16;
void gpuhist_owner_native_format(unsigned bpp) { assert(bpp == 16 || bpp == 32); trident_bpp=bpp; }
extern void gpuhist_owner_native_oom(void);
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (probe_framebuffer_hold) assert(xddx_fbman_hold(&port,&probe_framebuffer_hold) == -16);
    if (mutate) {
        mutate=false;
        if (s3) { memset(&s3v->config,0,sizeof(s3v->config)); memset(&s3v->layout,0,sizeof(s3v->layout)); }
        else memset(&trident->config,0,sizeof(trident->config));
        assert((s3 ? gpuhist_s3v_native_detach(s3v) : gpuhist_trident_native_detach(trident)) == -16);
    }
    if (++attempts == fail_at) { gpuhist_owner_native_oom(); return NULL; }
    void *p = calloc(1, bytes);
    if (p) ++allocations;
    return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes;
  if (probe_framebuffer_hold) assert(xddx_fbman_hold(&port,&probe_framebuffer_hold) == -16);
  assert(p && allocations); --allocations; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 1; }
static const struct xddx_services services = {.alloc=allocate, .free=release, .now_us=now};
unsigned gpuhist_owner_private_offset(void) { return sizeof(XF86DRISAREARec); }
void gpuhist_owner_native_failure(unsigned index) { fail_at=index; }
unsigned gpuhist_owner_native_attempts(void) { return attempts; }
unsigned gpuhist_owner_native_allocations(void) { return allocations; }
static int extension_request(ClientPtr client) { (void)client; return Success; }
static void extension_close(ExtensionEntry *entry) { (void)entry; ++extension_closes; }
static int prepare(const struct gpuhist_dri_physical *p, const struct gpuhist_s3v_layout *layout, void **out)
{
    return s3 ? gpuhist_s3v_native_prepare(p,layout,out) : gpuhist_trident_native_prepare(p,out);
}
static void framebuffer_conflicts(const struct gpuhist_dri_physical *p,
                                  const struct gpuhist_s3v_layout *layout)
{
    void *sentinel=(void *)1;
    /* The native manager is the actual shared implementation. A previous
     * XAA allocation cannot be silently overlapped/evicted by DRI setup. */
    port.fb_map=borrowed; port.fb_bytes=64;
    assert(xf86InitFBManagerLinear(&port.current->screen,0,32));
    probe_framebuffer_hold=true;
    FBLinearPtr linear=xf86AllocateOffscreenLinear(&port.current->screen,8,1,NULL,NULL,NULL);
    assert(linear);
    assert(prepare(p,layout,&sentinel) == -16 && !port.framebuffer_owner);
    /* Cached screens share the same device, including inactive screens. */
    port.screens[1].linears=port.current->linears; port.current->linears=NULL;
    assert(prepare(p,layout,&sentinel) == -16 && !port.framebuffer_owner);
    port.current->linears=port.screens[1].linears; port.screens[1].linears=NULL;
    xf86FreeOffscreenLinear(linear);
    probe_framebuffer_hold=false;
    ExaDriverRec exa={0}; port.current->exa=&exa;
    assert(prepare(p,layout,&sentinel) == -16 && !port.framebuffer_owner);
    port.current->exa=NULL;
    assert(sentinel == (void *)1);
    xddx_fbman_fini(port.current);
}
static void framebuffer_retained(void *identity)
{
    unsigned allocated=allocations, tried=attempts;
    unsigned long generation=serverGeneration;
    struct xddx_layout layout={0}; struct xddx_mode mode={0};
    assert(port.framebuffer_owner == identity);
    assert(xddx_fbman_hold(&port,identity) == -16);
    assert(xddx_fbman_release(&port,&port) == -13);
    port.framebuffer_owner=&port;
    assert((s3 ? gpuhist_s3v_native_release(identity) :
        gpuhist_trident_native_release(identity)) == -13);
    port.framebuffer_owner=identity; /* retained owner can retry, never replaced */
    assert(xddx_close(&port) == -16 && xddx_destroy(&port) == -16);
    assert(xddx_enter(&port,&layout,&mode) == -16 && xddx_leave(&port) == -16);
    assert(xddx_fill(&port,0,0,1,1,0) == -16 && xddx_sync(&port) == -16);
    assert(xddx_handoff_3d(&port) == -16 && xddx_handback_2d(&port) == -16);
    assert(xddx_cursor_move(&port,17,19) == -16 && !port.cursor_x && !port.cursor_y);
    assert(xddx_cursor_show(&port,true) == -16 && xddx_dpms(&port,0) == -16);
    assert(xddx_blank(&port,false) == -16 && xddx_damage_begin(&port,0,0,1,1) == -16);
    /* The family-owned hold must retain direct mappings too, including
     * before attach and after the original native backend detached. */
    void *mapping=(void *)1;
    unsigned char *fb=port.fb_map;
    unsigned long fb_bytes=port.fb_bytes;
    assert(pci_device_map_range(&port.dev,0,4096,0,&mapping) == 16 && !mapping);
    mapping=(void *)1;
    assert(pci_device_map_legacy(&port.dev,0xa0000,0x10000,0,&mapping) == 16 && !mapping);
    assert(!xf86MapDomainMemory(0,0,&port.dev,0xa0000,0x10000));
    assert(pci_device_unmap_range(&port.dev,fb,fb_bytes) == 16);
    assert(pci_device_unmap_legacy(&port.dev,fb,fb_bytes) == 16);
    xf86UnMapVidMem(0,fb,fb_bytes);
    assert(port.fb_map == fb && port.fb_bytes == fb_bytes);
    assert(!xf86InitFBManagerLinear(&port.current->screen,0,32));
    BoxRec box={0,0,64,64};
    assert(!xf86InitFBManager(&port.current->screen,&box));
    assert(!xf86InitFBManagerArea(&port.current->screen,4096,0));
    assert(!xf86PurgeUnlockedOffscreenAreas(&port.current->screen));
    assert(!xf86AllocateOffscreenLinear(&port.current->screen,8,1,NULL,NULL,NULL));
    xddx_free_owner(0); xddx_free_all(); xddx_reset_server(); xddx_forget_screen(0);
    assert(xf86Screens[0] == &scrn && port.current->open && port.current->scrn == &scrn);
    assert(port.framebuffer_owner == identity && serverGeneration == generation);
    assert(allocations == allocated && attempts == tried);
    uint32_t address=(uint32_t)(uintptr_t)identity;
    assert(xddx_references(address,address+1)); /* retained CKM data before backend attach too */
}
static void prepare_refusals(const struct gpuhist_dri_physical *p, const struct gpuhist_s3v_layout *layout)
{
    void *sentinel=(void *)1;
    assert(prepare(NULL,layout,&sentinel) == -22 && sentinel == (void *)1);
    assert(prepare(p,layout,NULL) == -22);
    struct gpuhist_dri_physical bad=*p;
    bad.device=0xffff;
    assert(prepare(&bad,layout,&sentinel) == -95);
    bad=*p; bad.generation=0;
    assert(prepare(&bad,layout,&sentinel) == -13);
    bad=*p; bad.port=NULL;
    assert(prepare(&bad,layout,&sentinel) == -13);
    bad=*p; bad.register_token=NULL;
    assert(prepare(&bad,layout,&sentinel) == -13);
    bad=*p; bad.register_bytes=0;
    assert(prepare(&bad,layout,&sentinel) == -13);
    bad=*p; ++bad.width;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; ++bad.height;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; ++bad.pitch;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; ++bad.visible_bytes;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; ++bad.framebuffer_bytes;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; bad.bpp=32;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; bad.bus=256;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; bad.slot=32;
    assert(prepare(&bad,layout,&sentinel) == -22);
    bad=*p; bad.function=8;
    assert(prepare(&bad,layout,&sentinel) == -22);
    scrn.depth=15;
    assert(prepare(p,layout,&sentinel) == -22); scrn.depth=16;
    scrn.bitsPerPixel=32;
    assert(prepare(p,layout,&sentinel) == -22); scrn.bitsPerPixel=16;
    scrn.virtualX=0;
    assert(prepare(p,layout,&sentinel) == -22); scrn.virtualX=64;
    scrn.displayWidth=63;
    assert(prepare(p,layout,&sentinel) == -22); scrn.displayWidth=64;
    scrn.videoRam=0;
    assert(prepare(p,layout,&sentinel) == -22); scrn.videoRam=4096;
    scrn.scrnIndex=-1;
    assert(prepare(p,layout,&sentinel) == -13); scrn.scrnIndex=0;
    xf86Screens[0]=NULL;
    assert(prepare(p,layout,&sentinel) == -13); xf86Screens[0]=&scrn;
    port.current->open=false;
    assert(prepare(p,layout,&sentinel) == -13); port.current->open=true;
    port.fault="setup-refusal";
    assert(prepare(p,layout,&sentinel) == -13); port.fault=NULL;
    if (s3) {
        struct gpuhist_s3v_layout invalid=*layout;
        assert(prepare(p,NULL,&sentinel) == -22);
        invalid.back=0;
        assert(prepare(p,&invalid,&sentinel) == -22);
        invalid=*layout; invalid.depth=invalid.back;
        assert(prepare(p,&invalid,&sentinel) == -22);
        invalid=*layout; invalid.texture=invalid.depth;
        assert(prepare(p,&invalid,&sentinel) == -22);
        invalid=*layout; invalid.texture_bytes=0;
        assert(prepare(p,&invalid,&sentinel) == -22);
        invalid=*layout; invalid.texture_bytes=UINT32_MAX;
        assert(prepare(p,&invalid,&sentinel) == -22);
        invalid=*layout; ++invalid.back;
        assert(prepare(p,&invalid,&sentinel) == -22);
        /* A page-aligned heap ending at VRAM includes the real cursor.
         * Failed preparation must leave the output/hold/allocation intact. */
        invalid=*layout; invalid.texture_bytes=p->framebuffer_bytes-invalid.texture;
        assert(prepare(p,&invalid,&sentinel) == -22 && !port.framebuffer_owner);
        invalid=*layout; invalid.texture=p->framebuffer_bytes-4096; invalid.texture_bytes=4096;
        assert(prepare(p,&invalid,&sentinel) == -22 && !port.framebuffer_owner);
        invalid=*layout; invalid.texture=p->framebuffer_bytes; invalid.texture_bytes=4096;
        assert(prepare(p,&invalid,&sentinel) == -22 && !port.framebuffer_owner);
        /* The last complete page BEFORE the cursor page is available.
         * Successful prepare/release uses the same actual native manager. */
        invalid=*layout; invalid.texture_bytes=p->framebuffer_bytes-4096-invalid.texture;
        void *edge=NULL;
        assert(!prepare(p,&invalid,&edge) && edge && port.framebuffer_owner == edge);
        assert(!gpuhist_s3v_native_release(edge) && !port.framebuffer_owner);
        invalid=*layout; invalid.texture=p->framebuffer_bytes-8192; invalid.texture_bytes=4096;
        edge=NULL;
        assert(!prepare(p,&invalid,&edge) && edge && port.framebuffer_owner == edge);
        assert(!gpuhist_s3v_native_release(edge) && !port.framebuffer_owner);
    } else {
        bad=*p; scrn.videoRam=16; bad.framebuffer_bytes=16384;
        assert(prepare(&bad,layout,&sentinel) == -22); scrn.videoRam=4096;
    }
    assert(sentinel == (void *)1);
}
int gpuhist_owner_native_attach(struct dri1_server *server, struct gpuhist_dri_transport *transport)
{
    assert(!attached && !allocations && (!s3v || !s3v->port) && (!trident || !trident->port));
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
    struct gpuhist_dri_physical physical={.port=&port, .generation=server->config.generation,
        .register_token=(void *)0x1000000, .register_bytes=server->config.register_bytes,
        .width=64, .height=64, .pitch=128, .bpp=16, .visible_bytes=8192,
        .framebuffer_bytes=4*1024*1024, .device=config.device, .bus=1};
    struct gpuhist_s3v_layout layout={8192,16384,24576,1024*1024};
    fail_at=0;
    framebuffer_conflicts(&physical,&layout);
    fail_at=failure; attempts=0;
    unsigned allocated=allocations, tried=attempts;
    prepare_refusals(&physical,&layout);
    assert(allocations == allocated && attempts == tried);
    if (!s3 && trident_bpp == 32) {
        scrn.depth=24; scrn.bitsPerPixel=32;
        physical.bpp=32; physical.pitch=256; physical.visible_bytes=16384;
        struct gpuhist_dri_physical bad=physical;
        void *sentinel=(void *)1;
        bad.pitch=128;
        assert(prepare(&bad,&layout,&sentinel) == -22 && sentinel == (void *)1);
        bad=physical; bad.bpp=24;
        assert(prepare(&bad,&layout,&sentinel) == -22 && sentinel == (void *)1);
        bad=physical; bad.framebuffer_bytes=4096; scrn.videoRam=4;
        assert(prepare(&bad,&layout,&sentinel) == -22 && sentinel == (void *)1);
        scrn.videoRam=4096;
    }
    void *prepared=NULL;
    assert(!(s3 ? gpuhist_s3v_native_prepare(&physical,&layout,&prepared) :
                  gpuhist_trident_native_prepare(&physical,&prepared)));
    if (s3) s3v=prepared;
    else trident=prepared;
    assert(allocations == allocated && attempts == tried);
    /* Reservation survives even before attach: a copied snapshot or a
     * second caller cannot overwrite the actual retained native record. */
    void *sentinel=(void *)1;
    assert((s3 ? gpuhist_s3v_native_prepare(&physical,&layout,&sentinel) :
                 gpuhist_trident_native_prepare(&physical,&sentinel)) == -16 && sentinel == (void *)1);
    assert((s3 ? gpuhist_s3v_native_release(&physical) :
                 gpuhist_trident_native_release(&physical)) == -22);
    /* Wrong scope, screen, existing GLX records and recursive attach refuse
     * before any original native allocation or replacement. */
    struct gpuhist_dri_screen_config *input=s3 ? &s3v->config : &trident->config;
    bool (*matches)(void *, struct xddx *, unsigned, unsigned, unsigned, unsigned) =
        s3 ? gpuhist_s3v_native_matches : gpuhist_trident_native_matches;
    void *native=s3 ? (void *)s3v : (void *)trident;
    framebuffer_retained(native);
    assert(matches(native,&port,config.device,1,0,0));
    /* A server restart can reuse addresses. The prepared generation, not
     * just pointer/PCI equality, must survive all provider entries. */
    ++serverGeneration;
    assert(!matches(native,&port,config.device,1,0,0));
    assert((s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport)) == -13);
    --serverGeneration;
    assert(allocations == baseline && !attempts);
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
    assert((s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport)) == -13);
    input->scrn=&scrn;
    port.glx[0].pending=1;
    assert((s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport)) < 0);
    port.glx[0].pending=0;
    port.historical_dri_backend=&port; /* foreign owner: no dereference or replacement */
    assert((s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport)) == -16);
    port.historical_dri_backend=NULL;
    assert(allocations == baseline && !attempts && port.alloc_owner == 2);
    mutate=true;
    int e=s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport);
    if (s3 ? s3v->port != NULL : trident->port != NULL)
        assert(!matches(native,&port,config.device,1,0,0));
    mutate=false;
    assert(port.alloc_owner == 2 && !extension_closes && CheckExtension("Retained-owner-fixture"));
    assert((s3 ? gpuhist_s3v_native_attach(s3v,server,transport) :
        gpuhist_trident_native_attach(trident,server,transport)) < 0);
    return e;
}
int gpuhist_owner_native_detach(void)
{
    assert(attached && xddx_current == &port);
    unsigned long generation=serverGeneration;
    if (s3 ? s3v->port != NULL : trident->port != NULL) {
        ++serverGeneration;
        assert((s3 ? gpuhist_s3v_native_detach(s3v) : gpuhist_trident_native_detach(trident)) == -13);
        serverGeneration=generation;
    }
    int e=s3 ? gpuhist_s3v_native_detach(s3v) : gpuhist_trident_native_detach(trident);
    /* Detaching the original backend alone cannot release native storage.
     * Production's named physical close releases after restoration, too. */
    assert(port.framebuffer_owner == (s3 ? (void *)s3v : (void *)trident));
    framebuffer_retained(s3 ? (void *)s3v : (void *)trident);
    if (e) {
        assert((s3 ? gpuhist_s3v_native_release(s3v) : gpuhist_trident_native_release(trident)) == -16);
        return e;
    }
    assert(!(s3 ? gpuhist_s3v_native_release(s3v) : gpuhist_trident_native_release(trident)));
    assert(!port.framebuffer_owner);
    assert(port.alloc_owner == 2 && port.current == &port.screens[0] && port.current->open);
    assert(!extension_closes && CheckExtension("Retained-owner-fixture") && scrn.driverPrivate == borrowed);
    for (unsigned i=0; i<64; ++i) assert(borrowed[i] == 0xd9);
    xddx_extensions_close(); assert(extension_closes == 1);
    xfree(borrowed); borrowed=NULL;
    xddx_free_all();
    assert(!allocations);
    xf86Screens[0]=NULL; screenInfo.screens[0]=NULL; screenInfo.numScreens=0;
    xddx_current=saved; saved=NULL; attached=false;
    assert(!(s3 ? gpuhist_s3v_native_detach(s3v) : gpuhist_trident_native_detach(trident)));
    return 0;
}
