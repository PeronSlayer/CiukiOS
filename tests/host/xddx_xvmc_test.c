/* Real shared XvMC/DIX service, original protocol functions and DDX bridge.
 * Only DDX decoder callbacks/owner authority are modeled, not a DRI provider.
 * SPDX-License-Identifier: MIT */
#include "xddx_xvmc.h"
#include "xddx_objects.h"
#include "xddx_protocol.h"
#include "resource.h"
#include "xf86xvpriv.h"
#include "xf86xvmc.h"
#include "X11/extensions/XvMC.h"
#include "X11/extensions/XvMCproto.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static struct xddx server;
static ScrnInfoRec scrn;
static ClientRec client, foreign;
static unsigned live, allocations, fail_at, creates[3], destroys[3], closes;
static bool lease = true, retirement = true;
static int driver_error, reply_words = 2;
static int destroy_error = -1;
static unsigned destroy_attempts[3];
static bool change_generation_on_destroy;
static uint64_t generation = 9;
static unsigned retirement_checks, refuse_retirement_at;
static unsigned access_checks, away_at;
static bool away_state;
static ScreenPtr screen;
static XvMCContextPtr last_context;
static unsigned last_adaptor;
static uint8_t reply[4096];
static unsigned written;

static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx; allocations++;
    if (fail_at && allocations == fail_at) return NULL;
    void *p = calloc(1, bytes); if (p) live++; return p;
}
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static bool authorize(void *ctx, uint64_t captured, bool retiring)
{
    assert(ctx == &scrn);
    if (retiring && ++retirement_checks == refuse_retirement_at) return false;
    if (!retiring && ++access_checks == away_at) {
        if (away_state) server.state = XDDX_AWAY;
        else scrn.vtSema = FALSE;
    }
    return lease && captured == generation && (!retiring || retirement);
}
static Bool close_lower(int index, ScreenPtr p)
{ assert(index == 0 && p == screen); closes++; return TRUE; }
static const struct xddx_services services = {.alloc=allocate, .free=release};
static int driver_create(unsigned kind, pointer *backing, int *n, CARD32 **data)
{
    creates[kind]++;
    if (driver_error) return driver_error;
    *backing = xcalloc(1, 16); *data = xcalloc(2, sizeof(CARD32));
    if (!*backing || !*data) { xfree(*backing); xfree(*data); *data=NULL; return BadAlloc; }
    (*data)[0]=0x12345678; (*data)[1]=kind; *n=reply_words; return Success;
}
static int context_create(ScrnInfoPtr s, XvMCContextPtr p, int *n, CARD32 **data)
{
    assert(s == &scrn && p->pScreen == screen && p->refcnt == 1);
    XvPortRecPrivatePtr port = p->port_priv;
    assert(port && port->pScrn == s && port->DevPriv.ptr == (void *)(uintptr_t)(p->adapt_num+1));
    last_context = p; last_adaptor=p->adapt_num;
    return driver_create(0, &p->driver_priv, n, data);
}
static Bool destroy_ready(unsigned kind)
{
    destroy_attempts[kind]++;
    if (destroy_error != (int)kind) return TRUE;
    server.fault = "modeled_device_destructor_refusal";
    return FALSE;
}
static void context_destroy(ScrnInfoPtr s, XvMCContextPtr p)
{
    assert(s == &scrn && !p->refcnt);
    if (!destroy_ready(0)) return;
    destroys[0]++; xfree(p->driver_priv); last_context=NULL;
    if (change_generation_on_destroy) generation++;
}
static int surface_create(ScrnInfoPtr s, XvMCSurfacePtr p, int *n, CARD32 **data)
{ assert(s==&scrn && p->context->driver_priv); return driver_create(1, &p->driver_priv, n, data); }
static void surface_destroy(ScrnInfoPtr s, XvMCSurfacePtr p)
{
    assert(s==&scrn && p->context->refcnt>=1);
    if (!destroy_ready(1)) return;
    destroys[1]++; xfree(p->driver_priv);
    if (change_generation_on_destroy) generation++;
}
static int subpicture_create(ScrnInfoPtr s, XvMCSubpicturePtr p, int *n, CARD32 **data)
{
    assert(s==&scrn && p->context->driver_priv); p->num_palette_entries=16; p->entry_bytes=4;
    memcpy(p->component_order,"YUV",4); return driver_create(2, &p->driver_priv, n, data);
}
static void subpicture_destroy(ScrnInfoPtr s, XvMCSubpicturePtr p)
{
    assert(s==&scrn && p->context->refcnt>=1);
    if (!destroy_ready(2)) return;
    destroys[2]++; xfree(p->driver_priv);
}
static XF86ImageRec image = {.id=0x34344149, .bits_per_pixel=8, .num_planes=1};
static XF86ImagePtr images[] = {&image};
static int image_ids[] = {0x34344149};
static XF86MCImageIDList compatible = {1, image_ids};
static XF86MCSurfaceInfoRec surface_info = {
    .surface_type_id=17, .chroma_format=XVMC_CHROMA_FORMAT_420, .max_width=2048, .max_height=2048,
    .subpicture_max_width=1024, .subpicture_max_height=1024, .mc_type=XVMC_MPEG_2, .compatible_subpictures=&compatible
};
static XF86MCSurfaceInfoPtr surfaces[] = {&surface_info};
static XF86MCAdaptorRec mc[2];
static XF86MCAdaptorPtr adaptors[] = {&mc[0], &mc[1]};
static DevUnion port_privates[2] = {{.ptr=(void *)1}, {.ptr=(void *)2}};
static XF86VideoAdaptorRec xv[2];
static XF86VideoAdaptorPtr video[] = {&xv[0], &xv[1]};

static void setup(void)
{
    assert(!live); memset(&server,0,sizeof(server)); memset(&scrn,0,sizeof(scrn));
    allocations=fail_at=0; lease=retirement=true; generation=9; driver_error=0; reply_words=2;
    destroy_error=-1; memset(destroy_attempts,0,sizeof(destroy_attempts));
    change_generation_on_destroy=false;
    surface_info.surface_type_id=17; image.id=image_ids[0]=0x34344149;
    surface_info.compatible_subpictures=&compatible;
    retirement_checks=refuse_retirement_at=0;
    memset(creates,0,sizeof(creates)); memset(destroys,0,sizeof(destroys)); closes=0;
    client=(ClientRec){.index=1}; foreign=(ClientRec){.index=2};
    server.sv=&services; server.state=XDDX_ACTIVE; server.alloc_owner=1; xddx_current=&server;
    struct xddx_screen *s=&server.screens[0]; screen=&s->screen;
    screen->myNum=0; screen->CloseScreen=close_lower;
    s->scrn=&scrn; s->used=true; s->entity=0; scrn.pScreen=screen; scrn.vtSema=TRUE;
    xf86Screens[0]=&scrn; server.current=s; s->adaptors=video; s->adaptor_count=2;
    for (unsigned i=0;i<2;i++) {
        char *name = i ? "second" : "first";
        xv[i]=(XF86VideoAdaptorRec){.name=name, .nPorts=1, .pPortPrivates=&port_privates[i]};
        mc[i]=(XF86MCAdaptorRec){.name=name, .num_surfaces=1, .surfaces=surfaces,
            .num_subpictures=1, .subpictures=images, .CreateContext=context_create, .DestroyContext=context_destroy,
            .CreateSurface=surface_create, .DestroySurface=surface_destroy,
            .CreateSubpicture=subpicture_create, .DestroySubpicture=subpicture_destroy};
    }
    assert(InitClientResources(&client) && InitClientResources(&foreign));
}
static void finish(Bool initialized)
{
    fail_at=0; lease=retirement=true; generation=9; server.fault=server.fault_hold=NULL;
    FreeClientResources(&client); FreeClientResources(&foreign);
    if (initialized) {
        assert(InitClientResources(&client));
        assert(screen->CloseScreen(0,screen));
        xvmcQueryVersionReq q={.reqType=CheckExtension(XvMCName)->base, .length=1, .xvmcReqType=xvmc_QueryVersion};
        unsigned used=99;
        assert(!xddx_xvmc_port(screen,0,0));
        assert(xddx_extension_dispatch(&client,&q,sizeof(q),reply,sizeof(reply),&used)==BadAccess && !used);
        FreeClientResources(&client);
    }
    assert(screen->CloseScreen==close_lower && !xddx_xvmc_unbind(screen));
    xddx_free_all(); assert(!live && !server.xvmc); xddx_current=NULL;
}
static void initialize(void)
{
    assert(!xddx_xvmc_bind(screen,9,authorize,&scrn));
    assert(xf86XvMCScreenInit(screen,2,adaptors));
    assert(screen->CloseScreen!=close_lower);
    assert(CheckExtension(XvMCName) && xddx_xvmc_port(screen,0,0) && xddx_xvmc_port(screen,1,0));
    pointer port=NULL;
    for (RESTYPE type=10; type<64 && !port; type++) port=LookupIDByType(xddx_xvmc_port(screen,1,0),type);
    assert(port && XvMCFindXvImage(port,image.id)==(XvImagePtr)&image && !XvMCFindXvImage(port,1));
}
static int request(ClientPtr who, void *p, unsigned bytes, unsigned capacity)
{
    xReq *h=p; h->reqType=CheckExtension(XvMCName)->base; h->length=bytes/4;
    memset(reply,0xa5,sizeof(reply)); written=99;
    return xddx_extension_dispatch(who,p,bytes,reply,capacity,&written);
}
static int make_context(XID id, unsigned a, unsigned w, unsigned h, unsigned capacity)
{
    xvmcCreateContextReq q={.xvmcReqType=xvmc_CreateContext,.context_id=id,
        .port=xddx_xvmc_port(screen,a,0),.surface_type_id=surface_info.surface_type_id,.width=w,.height=h};
    return request(&client,&q,sizeof(q),capacity);
}
static XID xid(unsigned n) { return ((XID)1<<CLIENTOFFSET)|n; }
static void lifecycle(void)
{
    setup(); assert(!xf86XvMCScreenInit(screen,2,adaptors)); initialize();
    xvmcQueryVersionReq ver={.xvmcReqType=xvmc_QueryVersion};
    assert(request(&client,&ver,sizeof(ver),sizeof(reply))==Success && written==32);
    xvmcQueryVersionReply *v=(void *)reply; assert(v->major==1 && v->minor==1);
    for(unsigned i=16;i<32;i++) assert(!reply[i]);
    xvmcListSurfaceTypesReq list={.xvmcReqType=xvmc_ListSurfaceTypes,.port=xddx_xvmc_port(screen,1,0)};
    assert(!request(&client,&list,sizeof(list),sizeof(reply)) && written==56);
    assert(((xvmcListSurfaceTypesReply *)reply)->num==1);
    xvmcListSubpictureTypesReq formats={.xvmcReqType=xvmc_ListSubpictureTypes,
        .port=xddx_xvmc_port(screen,1,0),.surface_type_id=17};
    assert(!request(&client,&formats,sizeof(formats),sizeof(reply)) && written>32);
    assert(((xvmcListSubpictureTypesReply *)reply)->num==1);
    assert(xf86XvMCRegisterDRInfo(screen,"viaXvMC","PCI:1:0:0",0,13,0)==Success);
    xvmcGetDRInfoReq info={.xvmcReqType=xvmc_GetDRInfo,.port=xddx_xvmc_port(screen,1,0)};
    assert(!request(&client,&info,sizeof(info),sizeof(reply)) && written==52);
    assert(((xvmcGetDRInfoReply *)reply)->minor==13 && !strcmp((char *)reply+32,"viaXvMC"));
    for(unsigned i=40+10;i<52;i++) assert(!reply[i]);
    assert(make_context(xid(1),1,0,480,sizeof(reply))==BadValue && !creates[0]);
    assert(make_context(xid(1),1,2049,480,sizeof(reply))==BadValue && !creates[0]);
    assert(!make_context(xid(1),1,640,480,sizeof(reply)) && last_adaptor==1 && written==40);
    assert(((xvmcCreateContextReply *)reply)->width_actual==640 && last_context->refcnt==1);
    assert(make_context(xid(1),1,640,480,sizeof(reply))==14 && creates[0]==1);
    assert(make_context(((XID)2<<CLIENTOFFSET)|2,0,640,480,sizeof(reply))==14 && creates[0]==1);
    xvmcCreateSurfaceReq surf={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1),.surface_id=xid(2)};
    assert(request(&foreign,&surf,sizeof(surf),sizeof(reply))==BadAccess && !creates[1]);
    assert(!request(&client,&surf,sizeof(surf),sizeof(reply)) && last_context->refcnt==2);
    xvmcCreateSubpictureReq sub={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(1),
        .subpicture_id=xid(3),.xvimage_id=0x34344149,.width=64,.height=64};
    assert(!request(&client,&sub,sizeof(sub),sizeof(reply)) && last_context->refcnt==3);
    assert(((xvmcCreateSubpictureReply *)reply)->num_palette_entries==16);
    assert(xddx_xvmc_busy(screen) && !screen->CloseScreen(0,screen) && !closes);
    xvmcDestroyContextReq dc={.xvmcReqType=xvmc_DestroyContext,.context_id=xid(1)};
    retirement=false; assert(request(&client,&dc,sizeof(dc),sizeof(reply))==BadAccess && last_context->refcnt==3);
    retirement=true; assert(!request(&client,&dc,sizeof(dc),sizeof(reply)) && last_context->refcnt==2 && !destroys[0]);
    assert(xddx_xvmc_unbind(screen)==-16);
    xvmcDestroySurfaceReq ds={.xvmcReqType=xvmc_DestroySurface,.surface_id=xid(2)};
    assert(!request(&client,&ds,sizeof(ds),sizeof(reply)) && last_context->refcnt==1 && destroys[1]==1);
    xvmcDestroySubpictureReq dp={.xvmcReqType=xvmc_DestroySubpicture,.subpicture_id=xid(3)};
    assert(!request(&client,&dp,sizeof(dp),sizeof(reply)) && !last_context && destroys[0]==1 && destroys[2]==1);
    assert(!xddx_xvmc_busy(screen)); finish(TRUE);
}
static void failures(void)
{
    setup(); initialize();
    driver_error=BadAlloc; assert(make_context(xid(1),0,640,480,sizeof(reply))==BadAlloc && !written);
    driver_error=0; assert(!make_context(xid(1),0,640,480,sizeof(reply)));
    generation=10; unsigned old=live; xddx_free_all(); xddx_free_owner(1);
    assert(live==old && xddx_xvmc_unbind(screen)==-16);
    xvmcDestroyContextReq d={.xvmcReqType=xvmc_DestroyContext,.context_id=xid(1)};
    assert(request(&client,&d,sizeof(d),sizeof(reply))==BadAccess && !destroys[0]);
    generation=9; server.state=XDDX_BORROWED_3D;
    assert(request(&client,&d,sizeof(d),sizeof(reply))==BadAccess && !destroys[0]);
    server.state=XDDX_ACTIVE; retirement=false; FreeClientResources(&client);
    assert(xddx_client_closing(&client) && !destroys[0]);
    retirement=true; FreeClientResources(&client); assert(destroys[0]==1);
    assert(InitClientResources(&client));
    old=destroys[0]; assert(make_context(xid(2),0,640,480,8)==BadAlloc && !written && destroys[0]==old+1);
    reply_words=20000; old=destroys[0];
    assert(make_context(xid(3),0,640,480,sizeof(reply))==BadAlloc && !written && destroys[0]==old+1);
    reply_words=2; lease=false; assert(make_context(xid(4),0,640,480,sizeof(reply))==BadAccess);
    lease=true; client.swapped=TRUE;
    xvmcQueryVersionReq q={.xvmcReqType=xvmc_QueryVersion}; q.reqType=CheckExtension(XvMCName)->base; q.length=0x0100;
    assert(xddx_extension_dispatch(&client,&q,sizeof(q),reply,sizeof(reply),&written)==BadImplementation);
    client.swapped=FALSE;
    surface_info.surface_type_id=(int)0x80000011u; image.id=image_ids[0]=(int)0x80001001u;
    assert(!make_context(xid(8),0,640,480,sizeof(reply)));
    xvmcCreateSubpictureReq high={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(8),
        .subpicture_id=xid(9),.xvimage_id=0x80001001u,.width=64,.height=64};
    assert(!request(&client,&high,sizeof(high),sizeof(reply)));
    xvmcListSubpictureTypesReq formats={.xvmcReqType=xvmc_ListSubpictureTypes,
        .port=xddx_xvmc_port(screen,0,0),.surface_type_id=0x80000011u};
    assert(!request(&client,&formats,sizeof(formats),sizeof(reply)));
    uint32_t wire_id; memcpy(&wire_id,reply+32,sizeof(wire_id)); assert(wire_id==0x80001001u);
    finish(TRUE);
}
static void allocation_cuts(void)
{
    unsigned failed=0, passed=0;
    for(unsigned cut=1;cut<=40;cut++) {
        setup(); assert(!xddx_xvmc_bind(screen,9,authorize,&scrn));
        fail_at=allocations+cut;
        Bool ok=xf86XvMCScreenInit(screen,2,adaptors);
        if(ok) {
            passed++;
            int e=make_context(xid(1),0,640,480,sizeof(reply));
            assert(e==Success || e==BadAlloc);
        } else {
            failed++; assert(screen->CloseScreen==close_lower && !xddx_xvmc_port(screen,0,0));
            fail_at=0; assert(xf86XvMCScreenInit(screen,2,adaptors)); ok=TRUE;
        }
        finish(ok);
    }
    assert(failed>=12 && passed); printf("XvMC allocation cuts: %u initial failures, %u initial successes PASS\n",failed,passed);
}
static void failed_destruction(void)
{
    for (unsigned kind=0; kind<3; kind++) for (unsigned disconnect=0; disconnect<2; disconnect++) {
        setup(); initialize();
        assert(!make_context(xid(1),0,640,480,sizeof(reply)));
        XID id=xid(1);
        if (kind==1) {
            xvmcCreateSurfaceReq q={.xvmcReqType=xvmc_CreateSurface,.context_id=id,.surface_id=xid(2)};
            assert(!request(&client,&q,sizeof(q),sizeof(reply))); id=xid(2);
        } else if (kind==2) {
            xvmcCreateSubpictureReq q={.xvmcReqType=xvmc_CreateSubpicture,.context_id=id,
                .subpicture_id=xid(2),.xvimage_id=0x34344149,.width=64,.height=64};
            assert(!request(&client,&q,sizeof(q),sizeof(reply))); id=xid(2);
        }
        unsigned allocations_held=live,refs=last_context->refcnt;
        destroy_error=kind;
        if (disconnect) FreeClientResources(&client);
        else {
            xvmcDestroyContextReq q={.xvmcReqType=kind==0?xvmc_DestroyContext:
                kind==1?xvmc_DestroySurface:xvmc_DestroySubpicture,.context_id=id};
            assert(request(&client,&q,sizeof(q),sizeof(reply))==BadAccess);
        }
        assert(server.fault && destroy_attempts[kind]==1 && !destroys[kind] &&
            last_context->refcnt==(int)refs && live==allocations_held && xddx_xvmc_busy(screen));
        if (disconnect) {
            ClientRec replacement={.index=client.index};
            assert(xddx_client_closing(&client) && !InitClientResources(&client) && !InitClientResources(&replacement));
        }
        /* Clearing the generic fault cannot bypass denied owner recovery. */
        server.fault=NULL; retirement=false;
        FreeClientResources(&client);
        assert(destroy_attempts[kind]==1 && live==allocations_held && xddx_client_closing(&client));
        destroy_error=-1; retirement=true;
        FreeClientResources(&client);
        assert(!xddx_client_closing(&client) && !xddx_client_active(&client) &&
            !last_context && destroys[kind]==1 && !xddx_xvmc_busy(screen));
        finish(TRUE);
    }
    /* A deleted context name is held by its last child. If that child
     * retires but context cleanup fails, retain the child DIX entry and
     * retry only context cleanup; never call the child destructor twice. */
    for (unsigned kind=1; kind<3; kind++) {
        setup(); initialize(); assert(!make_context(xid(1),0,640,480,sizeof(reply)));
        if (kind==1) {
            xvmcCreateSurfaceReq q={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1),.surface_id=xid(2)};
            assert(!request(&client,&q,sizeof(q),sizeof(reply)));
        } else {
            xvmcCreateSubpictureReq q={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(1),
                .subpicture_id=xid(2),.xvimage_id=0x34344149,.width=64,.height=64};
            assert(!request(&client,&q,sizeof(q),sizeof(reply)));
        }
        xvmcDestroyContextReq dc={.xvmcReqType=xvmc_DestroyContext,.context_id=xid(1)};
        assert(!request(&client,&dc,sizeof(dc),sizeof(reply)) && last_context->refcnt==1);
        destroy_error=0; FreeClientResources(&client);
        assert(server.fault && last_context && last_context->refcnt==1 && !destroys[0] &&
            destroys[kind]==1 && destroy_attempts[kind]==1 && xddx_client_closing(&client));
        server.fault=NULL; destroy_error=-1; FreeClientResources(&client);
        assert(!last_context && destroys[0]==1 && destroy_attempts[0]==2 && destroy_attempts[kind]==1 &&
            !xddx_xvmc_busy(screen) && !xddx_client_closing(&client));
        finish(TRUE);
    }
    setup(); initialize(); assert(!make_context(xid(1),0,640,480,sizeof(reply)));
    xvmcCreateSurfaceReq cs={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1),.surface_id=xid(2)};
    assert(!request(&client,&cs,sizeof(cs),sizeof(reply)));
    change_generation_on_destroy=true;
    xvmcDestroySurfaceReq ds={.xvmcReqType=xvmc_DestroySurface,.surface_id=xid(2)};
    assert(request(&client,&ds,sizeof(ds),sizeof(reply))==BadAccess && destroys[1]==1 && last_context->refcnt==2);
    /* No further work while stale. The fixture returns authority only to
     * prove that completed cleanup cannot execute a second time. */
    FreeClientResources(&client); assert(xddx_client_closing(&client) && destroy_attempts[1]==1);
    generation=9; change_generation_on_destroy=false; FreeClientResources(&client);
    assert(!last_context && !xddx_xvmc_busy(screen) && destroys[1]==1 && destroy_attempts[1]==1);
    finish(TRUE);
    setup(); initialize(); assert(!make_context(xid(1),0,640,480,sizeof(reply)));
    change_generation_on_destroy=true;
    xvmcDestroyContextReq dc={.xvmcReqType=xvmc_DestroyContext,.context_id=xid(1)};
    assert(request(&client,&dc,sizeof(dc),sizeof(reply))==BadAccess && destroys[0]==1);
    generation=9; change_generation_on_destroy=false;
    assert(request(&client,&cs,sizeof(cs),sizeof(reply))==BadAccess && !creates[1]);
    assert(!request(&client,&dc,sizeof(dc),sizeof(reply)) && destroy_attempts[0]==1 && !xddx_xvmc_busy(screen));
    finish(TRUE);
    puts("XvMC failed retirement: all void callbacks retain DIX/client/references; final-context retry never repeats completed child teardown PASS");
}
static void creation_cuts(void)
{
    for (unsigned kind=0;kind<3;kind++) for (unsigned cut=1;cut<=5;cut++) {
        setup(); initialize();
        if (kind) assert(!make_context(xid(1),0,640,480,sizeof(reply)));
        unsigned retained=live,calls=creates[kind];
        fail_at=allocations+cut;
        int error;
        if (!kind) error=make_context(xid(1),0,640,480,sizeof(reply));
        else if (kind==1) {
            xvmcCreateSurfaceReq q={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1),.surface_id=xid(2)};
            error=request(&client,&q,sizeof(q),sizeof(reply));
        } else {
            xvmcCreateSubpictureReq q={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(1),
                .subpicture_id=xid(2),.xvimage_id=0x34344149,.width=64,.height=64};
            error=request(&client,&q,sizeof(q),sizeof(reply));
        }
        assert(error==BadAlloc && !written && live==retained);
        if (cut<=3) assert(creates[kind]==calls); /* no driver allocation before reservation */
        if (kind) assert(last_context->refcnt==1);
        fail_at=0; finish(TRUE);
    }
    puts("XvMC retirement reservation: context/surface/subpicture allocation cuts before GPU publication and balanced rollback PASS");
}
static void screen_cuts(void)
{
    setup(); assert(!xddx_xvmc_bind(screen,9,authorize,&scrn));
    assert(!xf86XvMCScreenInit(screen,0,adaptors));
    assert(!xf86XvMCScreenInit(screen,2,NULL));
    mc[1].CreateSurface=NULL; assert(!xf86XvMCScreenInit(screen,2,adaptors)); mc[1].CreateSurface=surface_create;
    mc[1].name="missing"; assert(!xf86XvMCScreenInit(screen,2,adaptors));
    assert(screen->CloseScreen==close_lower && !xddx_xvmc_port(screen,0,0));
    mc[1].name="second"; assert(xf86XvMCScreenInit(screen,2,adaptors));
    retirement_checks=0; refuse_retirement_at=2;
    /* Outer upstream CloseScreen succeeds; inner bridge retains its private
     * and borrowed ports. Neither a client query nor creation may treat the
     * surviving owner binding as an initialized screen. */
    assert(!screen->CloseScreen(0,screen) && !closes && !xddx_xvmc_port(screen,0,0));
    xvmcQueryVersionReq q={.xvmcReqType=xvmc_QueryVersion};
    assert(request(&client,&q,sizeof(q),sizeof(reply))==BadAccess && !written);
    refuse_retirement_at=0; finish(TRUE);
    for (unsigned cut=1;cut<=2;cut++) {
        setup(); fail_at=allocations+cut;
        assert(xddx_xvmc_bind(screen,9,authorize,&scrn)==-12 && !server.screens[0].xvmc);
        finish(FALSE);
    }
    setup(); lease=false; assert(xddx_xvmc_bind(screen,9,authorize,&scrn)==-13); finish(FALSE);
    /* A descriptor with no subpictures needs no subpicture callbacks. The
     * whole upstream protocol refuses that optional request before dispatch. */
    setup(); assert(!xddx_xvmc_bind(screen,9,authorize,&scrn));
    mc[0].num_subpictures=0; mc[0].subpictures=NULL;
    mc[0].CreateSubpicture=NULL; mc[0].DestroySubpicture=NULL; surface_info.compatible_subpictures=NULL;
    assert(xf86XvMCScreenInit(screen,2,adaptors)); assert(!make_context(xid(11),0,640,480,sizeof(reply)));
    xvmcCreateSubpictureReq sub={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(11),
        .subpicture_id=xid(12),.xvimage_id=0x34344149,.width=64,.height=64};
    assert(request(&client,&sub,sizeof(sub),sizeof(reply))==BadMatch && !creates[2]);
    finish(TRUE);
}
static unsigned visits;
static int visit_error;
static bool visit_fault, visit_stale;
static XID visit_id;
static int visit_storage(ScreenPtr p, void *child, bool subpicture, void *ctx)
{
    assert(p == screen && ctx == &visits);
    XvMCContextPtr parent = subpicture ? ((XvMCSubpicturePtr)child)->context :
        ((XvMCSurfacePtr)child)->context;
    assert(parent == last_context && parent->refcnt == 3);
    visits++;
    assert(xddx_xvmc_transition_busy(screen) && xddx_leave(&server)==-16);
    assert(xddx_xvmc_access(screen, &client, visit_id, subpicture, visit_storage, ctx) == -13);
    assert(xddx_xvmc_unbind(screen) == -16 && !screen->CloseScreen(0, screen));
    unsigned attempts = destroy_attempts[subpicture ? 2 : 1];
    FreeResource(visit_id, RT_NONE);
    assert(destroy_attempts[subpicture ? 2 : 1] == attempts && parent->refcnt == 3);
    if (visit_fault) server.fault = "copy_transport_fault";
    if (visit_stale) generation++;
    return visit_error;
}
static void storage_access(void)
{
    setup(); initialize();
    assert(!make_context(xid(1), 0, 64, 64, sizeof(reply)));
    xvmcCreateSurfaceReq s = {.xvmcReqType=xvmc_CreateSurface,
        .context_id=xid(1), .surface_id=xid(2)};
    xvmcCreateSubpictureReq p = {.xvmcReqType=xvmc_CreateSubpicture,
        .context_id=xid(1), .subpicture_id=xid(3), .xvimage_id=image.id, .width=64, .height=64};
    assert(!request(&client, &s, sizeof(s), sizeof(reply)));
    assert(!request(&client, &p, sizeof(p), sizeof(reply)));
    visits=0; visit_error=0; visit_fault=visit_stale=false;
    ScreenRec foreign_screen = {.myNum=1};
    assert(xddx_xvmc_access(NULL,&client,xid(2),false,visit_storage,&visits)==-22);
    assert(xddx_xvmc_access(&foreign_screen,&client,xid(2),false,visit_storage,&visits)==-22);
    ScrnInfoRec other_scrn = {0};
    struct xddx_screen *other = &server.screens[1];
    other->scrn=&other_scrn; other->screen.myNum=1; other_scrn.pScreen=&other->screen;
    assert(xddx_xvmc_access(&other->screen,&client,xid(2),false,visit_storage,&visits)==-13);
    other->scrn=NULL;
    assert(xddx_xvmc_access(screen, &client,xid(2),false,NULL,&visits)==-22);
    ClientRec duplicate = {.index=client.index};
    ClientPtr denied[] = {NULL, &foreign, &duplicate};
    for (unsigned i=0; i<sizeof(denied)/sizeof(denied[0]); i++)
        assert(xddx_xvmc_access(screen, denied[i],xid(2),false,visit_storage,&visits)==-13);
    assert(xddx_xvmc_access(screen, &client,xid(1),false,visit_storage,&visits)==-13);
    assert(xddx_xvmc_access(screen, &client,xid(2),true,visit_storage,&visits)==-13);
    assert(xddx_xvmc_access(screen, &client,xid(3),false,visit_storage,&visits)==-13);
    assert(xddx_xvmc_access(screen, &client,xid(99),false,visit_storage,&visits)==-13 && !visits);
    for (unsigned kind=0; kind<2; kind++) {
        visit_id=xid(2+kind);
        assert(!xddx_xvmc_access(screen, &client,visit_id,kind,visit_storage,&visits));
        visit_error=-5;
        assert(xddx_xvmc_access(screen, &client,visit_id,kind,visit_storage,&visits)==-5);
        visit_error=0;
    }
    assert(visits==4);
    visit_id=xid(2);
    retirement=false;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    retirement=true; lease=false;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    lease=true; scrn.vtSema=FALSE;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    scrn.vtSema=TRUE; server.state=XDDX_AWAY;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    server.state=XDDX_BORROWED_3D;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    server.state=XDDX_ACTIVE; server.fault_hold="held";
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    server.fault_hold=NULL;
    assert(visits==4);
    visit_fault=true;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    assert(visits==5 && server.fault);
    server.fault=NULL; visit_fault=false; visit_stale=true;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13);
    assert(visits==6); visit_stale=false; generation=9;
    for(unsigned mode=0;mode<2;mode++) {
        access_checks=0;away_at=2;away_state=mode;
        assert(xddx_xvmc_access(screen,&client,visit_id,false,visit_storage,&visits)==-13);
        assert(access_checks==2 && visits==7+mode);
        away_at=0;scrn.vtSema=TRUE;server.state=XDDX_ACTIVE;
    }
    /* A failed original destructor freezes the child, even if the generic
     * fault is cleared. Copied storage cannot bypass staged retirement. */
    destroy_error=1;
    FreeResource(visit_id,RT_NONE); assert(server.fault);
    server.fault=NULL;
    assert(xddx_xvmc_access(screen, &client,visit_id,false,visit_storage,&visits)==-13 && visits==8);
    destroy_error=-1; finish(TRUE);
}
static XID reference_ids[3];
static unsigned reference_visits;
static int visit_references(ScreenPtr p, void *const *children, unsigned count, void *ctx)
{
    assert(p==screen && count==3 && ctx==&reference_visits);
    for(unsigned i=0;i<count;i++) {
        XvMCSurfacePtr s=children[i];
        assert(s->surface_id==reference_ids[i] && s->context==((XvMCSurfacePtr)children[0])->context);
        unsigned attempts=destroy_attempts[1]; FreeResource(reference_ids[i],RT_NONE);
        assert(destroy_attempts[1]==attempts);
    }
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,ctx)==-13);
    assert(!screen->CloseScreen(0,screen)); reference_visits++;
    if(visit_fault)server.fault="reference_callback_fault";
    if(visit_stale)generation++;
    return visit_error;
}
static unsigned surface_commits;
static void commit_references(void *const *children, unsigned count, void *ctx)
{
    assert(count == 3 && ctx == &reference_visits);
    for (unsigned i = 0; i < count; i++) assert(((XvMCSurfacePtr)children[i])->surface_id == reference_ids[i]);
    assert(xddx_xvmc_update_surfaces(screen, &client, reference_ids, 3,
                                    visit_references, commit_references, ctx) == -13);
    surface_commits++;
}
static void surface_references(void)
{
    setup(); initialize();
    assert(!make_context(xid(1),0,64,64,sizeof(reply)));
    xvmcCreateSurfaceReq s={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1)};
    for(unsigned i=0;i<3;i++) {
        reference_ids[i]=xid(2+i);s.surface_id=reference_ids[i];
        assert(!request(&client,&s,sizeof(s),sizeof(reply)));
    }
    assert(!make_context(xid(5),0,64,64,sizeof(reply)));
    s.context_id=xid(5);s.surface_id=xid(6);assert(!request(&client,&s,sizeof(s),sizeof(reply)));
    reference_visits=0;visit_error=0;visit_fault=visit_stale=false;
    XID saved=reference_ids[2];reference_ids[2]=xid(6);
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    reference_ids[2]=saved;
    assert(xddx_xvmc_access_surfaces(screen,&client,NULL,3,visit_references,&reference_visits)==-22);
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,0,visit_references,&reference_visits)==-22);
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,4,visit_references,&reference_visits)==-22);
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,NULL,&reference_visits)==-22);
    assert(xddx_xvmc_access_surfaces(screen,&foreign,reference_ids,3,visit_references,&reference_visits)==-13);
    assert(!reference_visits);
    assert(!xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits));
    visit_error=-5;assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-5);
    visit_error=0;lease=false;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    lease=true;retirement=false;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    retirement=true;scrn.vtSema=FALSE;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    scrn.vtSema=TRUE;server.state=XDDX_AWAY;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    server.state=XDDX_BORROWED_3D;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    server.state=XDDX_ACTIVE;assert(reference_visits==2);
    visit_fault=true;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    server.fault=NULL;visit_fault=false;visit_stale=true;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    generation=9;visit_stale=false;assert(reference_visits==4);
    surface_commits = 0;
    assert(xddx_xvmc_update_surfaces(screen,&client,reference_ids,3,visit_references,NULL,&reference_visits)==-22);
    assert(!xddx_xvmc_update_surfaces(screen,&client,reference_ids,3,visit_references,commit_references,&reference_visits));
    assert(surface_commits == 1);
    visit_error = -5;
    assert(xddx_xvmc_update_surfaces(screen,&client,reference_ids,3,visit_references,commit_references,&reference_visits)==-5);
    visit_error = 0; visit_stale = true;
    assert(xddx_xvmc_update_surfaces(screen,&client,reference_ids,3,visit_references,commit_references,&reference_visits)==-13);
    generation = 9; visit_stale = false; visit_fault = true;
    assert(xddx_xvmc_update_surfaces(screen,&client,reference_ids,3,visit_references,commit_references,&reference_visits)==-13);
    server.fault = NULL; visit_fault = false;
    assert(surface_commits == 1 && reference_visits == 8);
    destroy_error=1;FreeResource(reference_ids[0],RT_NONE);assert(server.fault);server.fault=NULL;
    assert(xddx_xvmc_access_surfaces(screen,&client,reference_ids,3,visit_references,&reference_visits)==-13);
    assert(reference_visits==8);destroy_error=-1;finish(TRUE);
}
static int visit_mixed(ScreenPtr p, void *const *children, unsigned count, void *ctx)
{
    assert(p==screen && count==2 && ctx==&visits);
    XvMCSurfacePtr surface=children[0];XvMCSubpicturePtr sub=children[1];
    assert(surface->surface_id==xid(2) && sub->subpicture_id==xid(3) && surface->context==sub->context);
    const XID ids[2]={xid(2),xid(3)};const bool types[2]={false,true};
    assert(xddx_xvmc_access_children(screen,&client,ids,types,2,visit_mixed,ctx)==-13);
    unsigned attempts=destroy_attempts[2];FreeResource(xid(3),RT_NONE);
    assert(attempts==destroy_attempts[2] && !screen->CloseScreen(0,screen));
    visits++;
    if(visit_fault)server.fault="mixed_callback_fault";
    if(visit_stale)generation++;
    return visit_error;
}
static unsigned mixed_commits;
static void commit_mixed(void *const *children, unsigned count, void *ctx)
{
    assert(count==2 && ctx==&visits && ((XvMCSurfacePtr)children[0])->surface_id==xid(2) &&
        ((XvMCSubpicturePtr)children[1])->subpicture_id==xid(3));
    const XID ids[2]={xid(2),xid(3)};const bool types[2]={false,true};
    assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,ctx)==-13);
    unsigned attempts=destroy_attempts[2];FreeResource(xid(3),RT_NONE);
    assert(destroy_attempts[2]==attempts && !screen->CloseScreen(0,screen));
    mixed_commits++;
}
static void mixed_references(void)
{
    setup();initialize();assert(!make_context(xid(1),0,64,64,sizeof(reply)));
    xvmcCreateSurfaceReq s={.xvmcReqType=xvmc_CreateSurface,.context_id=xid(1),.surface_id=xid(2)};
    assert(!request(&client,&s,sizeof(s),sizeof(reply)));
    xvmcCreateSubpictureReq p={.xvmcReqType=xvmc_CreateSubpicture,.context_id=xid(1),
        .subpicture_id=xid(3),.xvimage_id=0x34344149,.width=64,.height=64};
    assert(!request(&client,&p,sizeof(p),sizeof(reply)));
    const XID ids[2]={xid(2),xid(3)};const bool types[2]={false,true},wrong[2]={true,false};
    visits=0;visit_error=0;visit_fault=visit_stale=false;
    assert(xddx_xvmc_access_children(screen,&client,ids,NULL,2,visit_mixed,&visits)==-22);
    assert(xddx_xvmc_access_children(screen,&client,ids,wrong,2,visit_mixed,&visits)==-13);
    assert(xddx_xvmc_access_children(screen,&foreign,ids,types,2,visit_mixed,&visits)==-13);
    assert(!visits && !xddx_xvmc_access_children(screen,&client,ids,types,2,visit_mixed,&visits));
    assert(!make_context(xid(4),0,64,64,sizeof(reply)));
    p.context_id=xid(4);p.subpicture_id=xid(5);assert(!request(&client,&p,sizeof(p),sizeof(reply)));
    const XID different[2]={xid(2),xid(5)};
    assert(xddx_xvmc_access_children(screen,&client,different,types,2,visit_mixed,&visits)==-13 && visits==1);
    visit_error=-5;assert(xddx_xvmc_access_children(screen,&client,ids,types,2,visit_mixed,&visits)==-5);
    visit_error=0;visit_fault=true;
    assert(xddx_xvmc_access_children(screen,&client,ids,types,2,visit_mixed,&visits)==-13);
    server.fault=NULL;visit_fault=false;visit_stale=true;
    assert(xddx_xvmc_access_children(screen,&client,ids,types,2,visit_mixed,&visits)==-13);
    generation=9;visit_stale=false;assert(visits==4);
    mixed_commits=0;
    assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,NULL,&visits)==-22);
    assert(xddx_xvmc_update_children(screen,&client,ids,wrong,2,visit_mixed,commit_mixed,&visits)==-13);
    assert(xddx_xvmc_update_children(screen,&client,different,types,2,visit_mixed,commit_mixed,&visits)==-13);
    assert(xddx_xvmc_update_children(screen,&foreign,ids,types,2,visit_mixed,commit_mixed,&visits)==-13);
    assert(!xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits));
    assert(mixed_commits==1);
    visit_error=-5;
    assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits)==-5);
    visit_error=0;visit_stale=true;
    assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits)==-13);
    generation=9;visit_stale=false;visit_fault=true;
    assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits)==-13);
    visit_fault=false;server.fault=NULL;
    for(unsigned mode=0;mode<2;mode++) {
        access_checks=0;away_at=3;away_state=mode;
        assert(xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits)==-13);
        assert(access_checks==3 && mixed_commits==1);
        away_at=0;scrn.vtSema=TRUE;server.state=XDDX_ACTIVE;
    }
    assert(!xddx_xvmc_update_children(screen,&client,ids,types,2,visit_mixed,commit_mixed,&visits));
    assert(mixed_commits==2);
    destroy_error=-1;finish(TRUE);
    puts("XvMC mixed-child CPU commit: typed common parent, staged error, final fault/generation/VT refusal and exclusion through commit PASS");
}
static int visit_context(ScreenPtr p, void *parent, void *opaque)
{
    assert(p==screen && parent==last_context && opaque==&visits);visits++;
    assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,opaque)==-13);
    unsigned attempts=destroy_attempts[0];FreeResource(xid(1),RT_NONE);
    assert(destroy_attempts[0]==attempts && !screen->CloseScreen(0,screen));
    if(visit_fault)server.fault="context_callback_fault";
    if(visit_stale)generation++;
    return visit_error;
}
static void context_access(void)
{
    setup();initialize();assert(!make_context(xid(1),0,64,64,sizeof(reply)));
    visits=0;visit_error=0;visit_fault=visit_stale=false;
    assert(xddx_xvmc_access_context(NULL,&client,xid(1),visit_context,&visits)==-22);
    assert(xddx_xvmc_access_context(screen,&client,xid(1),NULL,&visits)==-22);
    assert(xddx_xvmc_access_context(screen,&foreign,xid(1),visit_context,&visits)==-13);
    assert(xddx_xvmc_access_context(screen,&client,xid(99),visit_context,&visits)==-13);
    assert(!visits && !xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits));
    visit_error=-5;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-5);
    visit_error=0;retirement=false;
    assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);retirement=true;
    lease=false;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);lease=true;
    scrn.vtSema=FALSE;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);scrn.vtSema=TRUE;
    server.state=XDDX_AWAY;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);
    server.state=XDDX_BORROWED_3D;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);
    server.state=XDDX_ACTIVE;assert(visits==2);
    visit_fault=true;assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);
    server.fault=NULL;visit_fault=false;visit_stale=true;
    assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13);
    generation=9;visit_stale=false;assert(visits==4);
    destroy_error=0;FreeResource(xid(1),RT_NONE);assert(server.fault);server.fault=NULL;
    assert(xddx_xvmc_access_context(screen,&client,xid(1),visit_context,&visits)==-13 && visits==4);
    destroy_error=-1;finish(TRUE);
    puts("XvMC context access: typed identity, owner/VT/retirement guard, reentry, fault/generation postcheck and retained destructor PASS");
}
static unsigned commits;
static void commit_context(void *parent, void *opaque)
{
    assert(parent == last_context && opaque == &visits);
    assert(xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, opaque) == -13);
    unsigned attempts = destroy_attempts[0];
    FreeResource(xid(1), RT_NONE);
    assert(destroy_attempts[0] == attempts);
    commits++;
}
static int stage_away(ScreenPtr p, void *parent, void *opaque)
{
    int error = visit_context(p, parent, opaque);
    scrn.vtSema = FALSE;
    return error;
}
static void context_updates(void)
{
    setup(); initialize(); assert(!make_context(xid(1), 0, 64, 64, sizeof(reply)));
    visits = commits = 0; visit_error = 0; visit_fault = visit_stale = false;
    assert(xddx_xvmc_update_context(screen, &client, xid(1), visit_context, NULL, &visits) == -22);
    assert(xddx_xvmc_update_context(screen, &client, xid(1), NULL, commit_context, &visits) == -22);
    assert(xddx_xvmc_update_context(screen, &foreign, xid(1), visit_context, commit_context, &visits) == -13);
    assert(!visits && !commits);
    assert(!xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, &visits));
    assert(visits == 1 && commits == 1);
    visit_error = -5;
    assert(xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, &visits) == -5);
    visit_error = 0; visit_stale = true;
    assert(xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, &visits) == -13);
    generation = 9; visit_stale = false; visit_fault = true;
    assert(xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, &visits) == -13);
    server.fault = NULL; visit_fault = false;
    assert(xddx_xvmc_update_context(screen, &client, xid(1), stage_away, commit_context, &visits) == -13);
    scrn.vtSema = TRUE;
    assert(visits == 5 && commits == 1);
    assert(!xddx_xvmc_update_context(screen, &client, xid(1), visit_context, commit_context, &visits));
    assert(visits == 6 && commits == 2);
    finish(TRUE);
    puts("XvMC CPU context commit: staged refusal, fault/generation/VT postchecks and exclusion through commit PASS");
}
int main(void)
{
    lifecycle(); failures(); failed_destruction(); storage_access(); surface_references(); mixed_references(); context_access(); context_updates(); creation_cuts(); allocation_cuts(); screen_cuts(); lifecycle();
    puts("X.Org 1.7.7 XvMC: whole screen bridge/protocol/resources, two adaptors, child references, identity/generation/3D/retirement refusal, reply rollback and repeated generations PASS");
    return 0;
}
