/* Real pinned X server I2C/CVT/EDID services. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "xddx_edid.h"
#include "xf86Modes.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include "xf86Module.h"
#include "fi1236.h"
#include "msp3430.h"
#include "tda9885.h"
#include "uda1380.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

static unsigned live, allocation, refuse;
static uint64_t clock_us;
static uint64_t now(void *ctx) { (void)ctx; return clock_us; }
static unsigned scl, sda, rise, samples, stretches, writes, delays;
static unsigned input, output, ack_sample;
static Bool nack, stuck;
static unsigned config_reads, config_fail;
static void *allocate(void *ctx, unsigned long size)
{
    (void)ctx;
    if (++allocation == refuse) return NULL;
    void *p = calloc(1, size); if (p) live++; return p;
}
static void release(void *ctx, void *p, unsigned long size)
{ (void)ctx; (void)size; assert(p && live); live--; free(p); }
static void delay(void *ctx, uint32_t us) { (void)ctx; assert(us < 1000000); delays += us; }
static int config_read(void *ctx, unsigned offset, uint32_t *out)
{
    (void)ctx; config_reads++;
    if (config_fail && config_reads == config_fail) return -5;
    *out = offset | (offset + 1) << 8 | (offset + 2) << 16 | (offset + 3) << 24;
    return 0;
}
static const struct xddx_services services = {.alloc = allocate, .free = release, .delay_us = delay, .config_read = config_read, .now_us = now};
static void entity_tests(struct xddx *p)
{
    unsigned before = live;
    assert(!xf86GetEntityPrivate(-1, 0) && !xf86GetEntityPrivate(0, -1));
    assert(!xf86GetEntityInfo(-1) && !xf86GetEntityInfo(1));
    assert(xf86GetNumEntityInstances(0) == 1 && xf86GetNumEntityInstances(-1) == -1);
    assert(!xf86IsEntityShared(0) && !xf86IsEntitySharable(0));
    xf86SetEntitySharable(0); assert(xf86IsEntitySharable(0) && !xf86IsEntityShared(0));
    xf86SetEntityShared(0); assert(xf86IsEntityShared(0));
    xf86SetPrimInitDone(-1); assert(!xf86IsPrimInitDone(0));
    xf86SetPrimInitDone(0); assert(xf86IsPrimInitDone(0));
    xf86ClearPrimInitDone(0); assert(!xf86IsPrimInitDone(0));
    p->alloc_owner = 1;
    assert(xf86AllocateEntityPrivateIndex() == 0);
    assert(!xf86GetEntityPrivate(0, 0)->ptr && !xf86GetEntityPrivate(0, 1));
    xf86GetEntityPrivate(0, 0)->val = 42;
    refuse = allocation + 1;
    assert(xf86AllocateEntityPrivateIndex() == -1);
    assert(p->entity_private_count == 1 && xf86GetEntityPrivate(0, 0)->val == 42 && p->alloc_owner == 1);
    refuse = 0;
    assert(xf86AllocateEntityPrivateIndex() == 1);
    assert(!xf86GetEntityPrivate(0, 1)->ptr && xf86GetEntityPrivate(0, 0)->val == 42);
    xddx_free_owner(1); assert(xf86GetEntityPrivate(0, 0)->val == 42);
    struct xddx second = {.sv = &services};
    xddx_current = &second; assert(!xf86GetEntityPrivate(0, 0));
    assert(!xf86IsEntityShared(0) && xf86AllocateEntityPrivateIndex() == 0);
    xf86GetEntityPrivate(0, 0)->val = 55; xddx_free_all(); assert(!second.entity_privates);
    xddx_current = p; assert(xf86GetEntityPrivate(0, 0)->val == 42);
    xddx_free_all(); assert(live == before && !p->entity_privates && !p->entity_private_count);
    p->alloc_owner = 0;
}
static unsigned power_events[8], power_count;
static void crtc_power(xf86CrtcPtr c, int mode) { power_events[power_count++] = 10 + mode; (void)c; }
static void output_power(xf86OutputPtr o, int mode) { power_events[power_count++] = 20 + mode; (void)o; }
static void crtc_tests(struct xddx *p)
{
    static const xf86CrtcFuncsRec funcs = {.dpms = crtc_power};
    static const xf86OutputFuncsRec ofuncs = {.dpms = output_power};
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0};
    ScrnInfoRec scrn = {.scrnIndex = 0, .privates = privates, .vtSema = TRUE};
    xf86Screens[0] = &scrn;
    unsigned before = live;
    refuse = allocation + 1;
    xf86CrtcConfigInit(&scrn, NULL); assert(p->fault && !privates[xf86CrtcConfigPrivateIndex].ptr);
    p->fault = NULL; refuse = 0;
    xf86CrtcConfigInit(&scrn, NULL);
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn); assert(cfg);
    xf86CrtcSetSizeRange(&scrn, 320, 200, 2048, 2048); assert(cfg->minWidth == 320 && cfg->maxHeight == 2048);
    for (unsigned fail = 1; fail <= 3; fail++) {
        unsigned held = live; refuse = allocation + fail;
        assert(!xf86CrtcCreate(&scrn, &funcs));
        assert(live == held && !cfg->num_crtc && !cfg->crtc); refuse = 0;
    }
    xf86CrtcPtr crtc = xf86CrtcCreate(&scrn, &funcs); assert(crtc && cfg->num_crtc == 1);
    assert(crtc->gamma_green == crtc->gamma_red + 256 && crtc->gamma_blue == crtc->gamma_red + 512);
    assert(crtc->crtc_to_framebuffer.matrix[0][0] == 65536 && crtc->crtc_to_framebuffer.matrix[1][0] == 0);
    assert(crtc->f_crtc_to_framebuffer.m[1][1] == 1 && crtc->rotation == RR_Rotate_0);
    crtc->enabled = TRUE;
    xf86OutputRec connected = {.crtc = crtc, .funcs = &ofuncs}, disconnected = {.funcs = &ofuncs};
    xf86OutputPtr outputs[] = {&connected, &disconnected}; cfg->output = outputs; cfg->num_output = 2;
    assert(xf86CrtcInUse(crtc));
    power_count = 0; xf86DPMSSet(&scrn, DPMSModeOff, 7);
    assert(power_count == 2 && power_events[0] == 23 && power_events[1] == 13);
    xf86DPMSSet(&scrn, DPMSModeOn, 7);
    assert(power_count == 4 && power_events[2] == 10 && power_events[3] == 20);
    scrn.vtSema = FALSE; xf86DPMSSet(&scrn, DPMSModeOff, 0); assert(power_count == 4);
    cfg->output = NULL; cfg->num_output = 0; assert(!xf86CrtcInUse(crtc));
    xf86CrtcDestroy(crtc); assert(!cfg->num_crtc);
    xfree(cfg->crtc); xfree(cfg); assert(live == before); xf86Screens[0] = NULL;
}
static void pixmap_tests(struct xddx *p)
{
    ScreenRec screen = {0}; unsigned char pixels[32];
    unsigned before = live;
    refuse = allocation + 1;
    assert(!GetScratchPixmapHeader(&screen, 4, 2, 24, 32, 16, pixels)); refuse = 0;
    assert(!GetScratchPixmapHeader(&screen, -1, 2, 24, 32, 16, pixels));
    PixmapPtr pixmap = GetScratchPixmapHeader(&screen, 4, 2, 24, 32, 16, pixels);
    assert(pixmap && pixmap->drawable.pScreen == &screen && pixmap->devPrivate.ptr == pixels);
    assert(pixmap->drawable.width == 4 && pixmap->drawable.height == 2 && pixmap->devKind == 16);
    assert(pixmap->drawable.type == DRAWABLE_PIXMAP && pixmap->drawable.bitsPerPixel == 32);
    FreeScratchPixmapHeader(pixmap); assert(live == before);
    ScrnInfoRec scrn = {.scrnIndex = 0, .depth = 24, .rgbBits = 8};
    p->screens[0].scrn = &scrn; p->current = &p->screens[0]; scrn.pScreen = &p->screens[0].screen;
    xf86Screens[0] = &scrn;
    assert(fbScreenInit(scrn.pScreen, pixels, 4, 2, 96, 96, 4, 32));
    assert(xf86GetDepth() == 24);
    xf86EnableDisableFBAccess(0, FALSE); assert(!scrn.pScreen->pixmap.devPrivate.ptr && scrn.pixmapPrivate.ptr == pixels);
    xf86EnableDisableFBAccess(0, FALSE); assert(scrn.pixmapPrivate.ptr == pixels);
    xf86EnableDisableFBAccess(0, TRUE); assert(scrn.pScreen->pixmap.devPrivate.ptr == pixels);
    xf86EnableDisableFBAccess(0, TRUE); assert(scrn.pScreen->pixmap.devPrivate.ptr == pixels);
    xf86EnableDisableFBAccess(-1, TRUE); xf86EnableDisableFBAccess(MAXSCREENS, FALSE);
    p->current = NULL; p->screens[0].scrn = NULL; xf86Screens[0] = NULL;
    assert(xf86GetDepth() == -1);
}
static unsigned property_calls;
static Bool property_accept;
static Bool set_property(xf86OutputPtr o, Atom a, RRPropertyValuePtr v)
{ (void)o; assert(a && v); property_calls++; return property_accept; }
static void property_tests(void)
{
    static const xf86OutputFuncsRec ops = {.set_property = set_property};
    xf86OutputRec native = {.funcs = &ops};
    RROutputRec output = {.devPrivate = &native};
    unsigned before = live;
    INT32 values[] = {0, 100};
    assert(RRConfigureOutputProperty(&output, 1, TRUE, TRUE, FALSE, 1, values) == BadMatch);
    assert(!output.properties && live == before);
    assert(RRConfigureOutputProperty(NULL, 1, FALSE, FALSE, FALSE, 0, NULL) == BadValue);
    assert(RRConfigureOutputProperty(&output, 1, FALSE, FALSE, FALSE, -1, NULL) == BadValue);
    for (unsigned fail = 1; fail <= 2; fail++) {
        refuse = allocation + fail;
        assert(RRConfigureOutputProperty(&output, 1, TRUE, TRUE, TRUE, 2, values) == BadAlloc);
        refuse = 0; assert(!output.properties && live == before);
    }
    assert(RRConfigureOutputProperty(&output, 1, TRUE, TRUE, TRUE, 2, values) == Success);
    RRPropertyPtr prop = RRQueryOutputProperty(&output, 1); assert(prop && prop->num_valid == 2);
    assert(RRConfigureOutputProperty(&output, 1, TRUE, TRUE, FALSE, 2, values) == BadAccess);
    unsigned held = live; INT32 changed[] = {-10, 90}; refuse = allocation + 1;
    assert(RRConfigureOutputProperty(&output, 1, TRUE, TRUE, TRUE, 2, changed) == BadAlloc);
    refuse = 0; assert(live == held && prop->valid_values[0] == 0);
    CARD32 data[] = {0x11112222, 0x33334444, 0x55556666};
    assert(RRChangeOutputProperty(&output, 2, 19, 7, 0, 1, data, TRUE, FALSE) == BadValue);
    assert(RRChangeOutputProperty(&output, 2, 19, 32, 0, ~0ul, data, TRUE, FALSE) == BadValue);
    assert(RRChangeOutputProperty(&output, 2, 19, 32, 0, 1, NULL, TRUE, FALSE) == BadValue);
    property_accept = FALSE; property_calls = 0;
    assert(RRChangeOutputProperty(&output, 2, 19, 32, 0, 1, data, TRUE, TRUE) == BadValue);
    assert(!RRQueryOutputProperty(&output, 2) && live == held && property_calls == 1);
    property_accept = TRUE;
    assert(RRChangeOutputProperty(&output, 1, 19, 32, 0, 2, data, TRUE, TRUE) == Success);
    assert(output.pendingProperties && prop->pending.size == 2 && !prop->current.data);
    assert(RRGetOutputProperty(&output, 1, TRUE) == &prop->pending);
    assert(RRPostPendingProperties(&output) && !output.pendingProperties);
    assert(prop->current.size == 2 && !memcmp(prop->current.data, data, 8));
    CARD32 replacement[] = {data[0], data[1] ^ 0x10000000};
    assert(RRChangeOutputProperty(&output, 1, 19, 32, 0, 2, replacement, FALSE, TRUE) == Success);
    refuse = allocation + 1; assert(!RRPostPendingProperties(&output)); refuse = 0;
    assert(output.pendingProperties && !memcmp(prop->current.data, data, 8));
    assert(RRPostPendingProperties(&output));
    assert(!memcmp(prop->current.data, replacement, 8)); /* compare all bytes */
    assert(RRChangeOutputProperty(&output, 1, 19, 32, PropModeAppend, 1, data + 2, FALSE, FALSE) == Success);
    assert(prop->current.size == 3 && ((CARD32 *)prop->current.data)[2] == data[2]);
    assert(RRChangeOutputProperty(&output, 1, 19, 32, PropModePrepend, 1, data + 2, FALSE, FALSE) == Success);
    assert(prop->current.size == 4 && ((CARD32 *)prop->current.data)[0] == data[2] &&
           ((CARD32 *)prop->current.data)[1] == replacement[0]);
    assert(RRChangeOutputProperty(&output, 1, 31, 32, PropModeAppend, 1, data, FALSE, FALSE) == BadMatch);
    for (unsigned fail = 1; fail <= 2; fail++) {
        held = live; refuse = allocation + fail;
        assert(RRChangeOutputProperty(&output, 3, 19, 32, 0, 1, data, TRUE, FALSE) == BadAlloc);
        refuse = 0; assert(live == held && !RRQueryOutputProperty(&output, 3));
    }
    assert(RRConfigureOutputProperty(&output, 1, FALSE, FALSE, TRUE, 0, NULL) == Success);
    assert(!prop->pending.data && !prop->is_pending);
    RRDeleteOutputProperty(&output, 1); assert(!output.properties && live == before);
    assert(RRConfigureOutputProperty(&output, 4, FALSE, TRUE, FALSE, 2, values) == Success);
    RRDeleteAllOutputProperties(&output); RRDeleteAllOutputProperties(&output);
    assert(RRConfigureOutputProperty(&output, 5, TRUE, FALSE, FALSE, 0, NULL) == Success);
    output.pendingProperties = TRUE; assert(RRPostPendingProperties(&output)); /* both empty, no NULL memcmp */
    RRDeleteAllOutputProperties(&output);
    assert(!output.properties && !output.pendingProperties && live == before && output.property_serial >= 4);
}
static xf86MonPtr output_edid(void)
{
    xf86MonPtr m = xcalloc(1, sizeof(*m)); assert(m);
    m->rawData = xcalloc(1, 128); assert(m->rawData);
    m->ver.version = 1; m->ver.revision = 3;
    m->features.hsize = 30; m->features.vsize = 20;
    m->timings1.t1 = 1u << 5; /* established 640x480@60 */
    return m;
}
static void output_tests(void)
{
    static const xf86OutputFuncsRec ops = {.dpms = output_power};
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0}; MonRec monitor = {0};
    ScrnInfoRec scrn = {.scrnIndex = 0, .privates = privates, .monitor = &monitor};
    unsigned before = live;
    xf86CrtcConfigInit(&scrn, NULL); xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    for (unsigned fail = 1; fail <= 3; fail++) {
        unsigned held = live; refuse = allocation + fail;
        assert(!xf86OutputCreate(&scrn, &ops, "DVI-0")); refuse = 0;
        assert(!cfg->num_output && !cfg->output && live == held);
    }
    xf86OutputPtr a = xf86OutputCreate(&scrn, &ops, "VGA-0");
    xf86OutputPtr b = xf86OutputCreate(&scrn, &ops, "DVI-0");
    assert(a && b && cfg->num_output == 2 && a->use_screen_monitor && !b->use_screen_monitor);
    RROutputRec rr = {.devPrivate = a}; a->randr_output = &rr;
    xf86MonPtr m = output_edid(); xf86OutputSetEDID(a, m);
    assert(a->MonInfo == m && monitor.DDC == m && a->mm_width == 300 && a->mm_height == 200);
    RRPropertyPtr property = rr.properties; assert(property && property->current.size == 128);
    unsigned held = live; xf86OutputSetEDID(a, m); assert(a->MonInfo == m);
    /* compatibility monitor modes are retained by the monitor, not output */
    assert(live >= held);
    m = output_edid(); m->features.hsize = m->features.vsize = 0;
    m->det_mon[0].type = DT; m->det_mon[0].section.d_timings.h_size = 310;
    m->det_mon[0].section.d_timings.v_size = 210;
    xf86OutputSetEDID(b, m); assert(b->mm_width == 310 && b->mm_height == 210);
    xf86OutputDestroy(a); assert(cfg->num_output == 1 && cfg->output[0] == b && !monitor.DDC);
    assert(!rr.properties); RRDeleteAllOutputProperties(&rr);
    xf86OutputDestroy(b); assert(!cfg->num_output);
    while (monitor.Modes) xf86DeleteMode(&monitor.Modes, monitor.Modes);
    xfree(cfg->output); xfree(cfg); assert(live == before);
}
static void edid_mode_tests(void)
{
    unsigned before = live;
    xf86MonPtr m = output_edid();
    m->features.msc = 2; /* first detailed timing is preferred */
    struct detailed_timings *t = &m->det_mon[0].section.d_timings;
    m->det_mon[0].type = DT;
    *t = (struct detailed_timings){.clock = 65000000, .h_active = 1024, .h_blanking = 320,
        .h_sync_off = 24, .h_sync_width = 136, .v_active = 768, .v_blanking = 38,
        .v_sync_off = 3, .v_sync_width = 6, .sync = 3};
    m->timings2[0] = (struct std_timings){.hsize = 1280, .vsize = 1024, .refresh = 60};
    m->timings2[1] = (struct std_timings){.hsize = 1360, .vsize = 765, .refresh = 60};
    /* Non-DMT standard timing exercises GTF on EDID 1.3. */
    m->timings2[2] = (struct std_timings){.hsize = 1232, .vsize = 700, .refresh = 60};
    m->det_mon[1].type = DS_EST_III;
    m->det_mon[1].section.est_iii[0] = 1; /* bit zero: 1152x864@75 */
    m->det_mon[1].section.est_iii[5] = 15; /* reserved bits must not index table */
    unsigned start = allocation;
    DisplayModePtr modes = xf86DDCGetModes(0, m); assert(modes);
    unsigned count = 0; Bool detailed = FALSE, established = FALSE, lowbit = FALSE, gtf = FALSE, hdtv = FALSE;
    for (DisplayModePtr mode = modes; mode; mode = mode->next) {
        count++; assert(mode->name && mode->HTotal > mode->HDisplay && mode->VTotal > mode->VDisplay);
        if (mode->HDisplay == 1024) {
            detailed = TRUE; assert(mode->Clock == 65000 && mode->HSyncStart == 1048 &&
                mode->VSyncEnd == 777 && (mode->type & M_T_PREFERRED));
        }
        established |= mode->HDisplay == 640; lowbit |= mode->HDisplay == 1152;
        gtf |= mode->HDisplay == 1232; hdtv |= mode->HDisplay == 1366;
    }
    unsigned allocations = allocation - start;
    assert(count == 6 && detailed && established && lowbit && gtf && hdtv);
    while (modes) xf86DeleteMode(&modes, modes);
    for (unsigned fail = 1; fail <= allocations; fail++) {
        unsigned held = live; refuse = allocation + fail;
        modes = xf86DDCGetModes(0, m); refuse = 0;
        assert(!modes && live == held);
    }
    /* 1.4 selects CVT for non-DMT timing; digital permits reduced blanking. */
    m->ver.revision = 4; modes = xf86DDCGetModes(0, m); assert(modes);
    while (modes) xf86DeleteMode(&modes, modes);
    memcpy(m->vendor.name, "EPI", 4); m->vendor.prod_id = 59264; t->clock = 135000000;
    modes = xf86DDCGetModes(0, m); assert(modes && modes->Clock == 108880);
    while (modes) xf86DeleteMode(&modes, modes);
    memcpy(m->vendor.name, "FCM", 4); m->vendor.prod_id = 13600;
    t->h_size = 31; t->v_size = 21; xf86DDCApplyQuirks(0, m);
    assert(t->h_size == 310 && t->v_size == 210);
    assert(!xf86DDCGetModes(0, NULL));
    assert(!xf86GTFMode(0, 768, 60, 0, 0) && !xf86GTFMode(1024, 768, NAN, 0, 0));
    xfree(m->rawData); xfree(m); assert(live == before);
}
static void edid_ownership_tests(void)
{
    unsigned before=live; unsigned char raw[256]={0}; raw[18]=1;raw[19]=3;
    xf86MonPtr original=xddx_edid_copy(0,raw,sizeof(raw));assert(original && original->rawData!=raw);
    raw[20]=123;assert(original->rawData[20]==0);
    original->flags|=EDID_COMPLETE_RAWDATA;original->no_sections=1;
    xf86MonPtr clone=xddx_edid_clone(original);
    assert(clone && clone!=original && clone->rawData!=original->rawData && !memcmp(clone->rawData,original->rawData,256));
    xfree(original->rawData);xfree(original);assert(clone->rawData[18]==1);
    for(unsigned fail=1;fail<=2;fail++) {
        unsigned held=live;refuse=allocation+fail;
        assert(!xddx_edid_copy(0,raw,sizeof(raw)));refuse=0;assert(live==held);
        refuse=allocation+fail;assert(!xddx_edid_clone(clone));refuse=0;assert(live==held);
    }
    assert(!xddx_edid_copy(0,raw,127));raw[18]=99;
    unsigned held=live;assert(!xddx_edid_copy(0,raw,128) && live==held);
    xfree(clone->rawData);xfree(clone);assert(live==before);
}
static unsigned gamma_calls;
static void set_gamma(xf86CrtcPtr c, CARD16 *r, CARD16 *g, CARD16 *b, int size)
{
    assert(size == c->gamma_size && r == c->gamma_red && g == c->gamma_green && b == c->gamma_blue);
    assert(r[size-1] == 17 && g[size-1] == 18 && b[size-1] == 19); gamma_calls++;
}
static void randr_record_tests(void)
{
    unsigned before = live;
    ScreenRec screen = {0}; struct xddx_randr state;
    assert(!RRFirstOutput(NULL) && !RRFirstOutput(&screen));
    assert(xddx_randr_init(&screen, &state) && !xddx_randr_init(&screen, &state));
    assert(!RRFirstOutput(&screen));
    struct _rrCrtc first = {.pScreen=&screen}, second = {.pScreen=&screen};
    RROutputRec a = {.crtc=&second}, b = {.crtc=&first}, primary = {0};
    RROutputPtr outputs[] = {&a,&b,&primary}; RRCrtcPtr crtcs[] = {&first,&second};
    state.numCrtcs=2; state.crtcs=crtcs; state.numOutputs=3; state.outputs=outputs;
    assert(RRFirstOutput(&screen)==&b); state.primaryOutput=&a; assert(RRFirstOutput(&screen)==&a);
    state.primaryOutput=&primary; assert(RRFirstOutput(&screen)==&b);
    primary.crtc=&second; assert(RRFirstOutput(&screen)==&primary);
    static const xf86CrtcFuncsRec funcs = {.gamma_set=set_gamma};
    ScrnInfoRec scrn = {.vtSema=TRUE}; xf86CrtcRec native = {.scrn=&scrn,.funcs=&funcs,.active=TRUE,.gamma_size=2};
    native.gamma_red=xcalloc(6,sizeof(CARD16)); assert(native.gamma_red);
    native.gamma_green=native.gamma_red+2; native.gamma_blue=native.gamma_green+2;
    first.devPrivate=&native; first.gammaSize=512;
    CARD16 *ramps=xcalloc(3*512,sizeof(CARD16)); assert(ramps);
    first.gammaRed=ramps; first.gammaGreen=ramps+512; first.gammaBlue=ramps+1024;
    CARD16 r[512]={0},g[512]={0},bdata[512]={0}; r[511]=17;g[511]=18;bdata[511]=19;
    gamma_calls=0; refuse=allocation+1;
    assert(!RRCrtcGammaSet(&first,r,g,bdata)); refuse=0;
    assert(native.gamma_size==2 && !gamma_calls); /* allocation error preserved old capacity */
    assert(RRCrtcGammaSet(&first,r,g,bdata) && gamma_calls==1 && native.gamma_size==512);
    assert(native.gamma_green==native.gamma_red+512 && native.gamma_blue==native.gamma_green+512);
    scrn.vtSema=FALSE; assert(RRCrtcGammaSet(&first,r,g,bdata) && gamma_calls==1);
    scrn.vtSema=TRUE; native.active=FALSE; assert(RRCrtcGammaSet(&first,r,g,bdata) && gamma_calls==1);
    first.gammaSize=0; assert(!RRCrtcGammaSet(&first,r,g,bdata)); first.gammaSize=512;
    first.devPrivate=NULL; assert(!RRCrtcGammaSet(&first,r,g,bdata));
    screen.randr_private=NULL; assert(!RRCrtcGammaSet(&first,r,g,bdata));
    xfree(native.gamma_red); xfree(ramps); assert(live==before);
}
static unsigned fired, repeat, fired_owner;
static CARD32 on_timer(OsTimerPtr t, CARD32 at, pointer arg)
{
    (void)t; assert(arg == &fired && at == (CARD32)(clock_us / 1000));
    fired++; fired_owner = (unsigned)xddx_current->alloc_owner;
    return repeat ? (repeat--, 10) : 0;
}
static void timer_tests(struct xddx *p)
{
    unsigned before = live; fired = repeat = 0; clock_us = 100000;
    p->alloc_owner = 1; refuse = allocation + 1;
    assert(!TimerSet(NULL, 0, 10, on_timer, &fired)); refuse = 0;
    OsTimerPtr a = TimerSet(NULL, 0, 10, on_timer, &fired); assert(a);
    p->alloc_owner = 2;
    OsTimerPtr b = TimerSet(NULL, 0, 20, on_timer, &fired); assert(b);
    clock_us = 109000; TimerCheck(); assert(!fired);
    clock_us = 110000; repeat = 1; TimerCheck(); assert(fired == 1 && fired_owner == 1 && p->alloc_owner == 2);
    /* Repeating callbacks retain the screen owner that scheduled them. */
    clock_us = 120000; TimerCheck(); assert(fired == 3 && p->alloc_owner == 2);
    assert(!TimerForce(a));
    TimerSet(a, 0, 10, on_timer, &fired);
    TimerSet(a, TimerForceOld, 10, on_timer, &fired); assert(fired == 4);
    TimerCancel(a); clock_us += 20000; TimerCheck(); assert(fired == 4);
    assert(TimerSet(a, 0, 0, on_timer, &fired) == a);
    /* An expired absolute timer invokes once, then uses a relative repeat. */
    repeat = 1; TimerSet(a, TimerAbsolute, 100, on_timer, &fired); assert(fired == 5 && fired_owner == 1);
    TimerCheck(); assert(fired == 5); clock_us += 10000; TimerCheck(); assert(fired == 6);
    TimerFree(a); TimerFree(b); assert(live == before);
    clock_us = (uint64_t)0xfffffff8u * 1000;
    a = TimerSet(NULL, 0, 16, on_timer, &fired); clock_us += 15000; TimerCheck(); assert(fired == 6);
    clock_us += 1000; TimerCheck(); assert(fired == 7); TimerFree(a);
    struct xddx isolated = {.sv = &services};
    p->alloc_owner = 1; a = TimerSet(NULL, 0, 10, on_timer, &fired); assert(a);
    p->alloc_owner = 2; TimerSet(a, 0, 10, on_timer, &fired);
    xddx_current = &isolated; clock_us += 10000; TimerCheck(); assert(fired == 7); xddx_current = p;
    xddx_free_owner(1); assert(!p->timers); TimerCheck(); assert(fired == 7 && live == before);
    p->alloc_owner = 0;
}
static void loader_tests(void)
{
    int maj = -1, min = -1;
    XF86ModReqInfo req = {.majorversion = 1, .minorversion = 2};
    assert(LoadSubModule(NULL, "xaa", NULL, NULL, NULL, &req, &maj, &min) && !maj && !min);
    req.minorversion = 3;
    assert(!LoadSubModule(NULL, "xaa", NULL, NULL, NULL, &req, &maj, &min) && maj == LDR_MISMATCH);
    req.minorversion = 2; req.patchlevel = 2;
    assert(!LoadSubModule(NULL, "xaa", NULL, NULL, NULL, &req, &maj, &min) && maj == LDR_MISMATCH);
    req.patchlevel = 1; req.abiclass = ABI_CLASS_VIDEODRV; req.abiversion = SET_ABI_VERSION(6, 0);
    assert(LoadSubModule(NULL, "xaa", NULL, NULL, NULL, &req, &maj, &min));
    req.abiversion = SET_ABI_VERSION(7, 0);
    assert(!LoadSubModule(NULL, "xaa", NULL, NULL, NULL, &req, &maj, &min) && maj == LDR_MISMATCH);
    assert(!LoadSubModule(NULL, "not-linked", NULL, NULL, NULL, NULL, &maj, &min) && maj == LDR_NOENT);
    assert(!LoadSubModule(NULL, NULL, NULL, NULL, NULL, NULL, &maj, &min) && maj == LDR_BADUSAGE);
    assert(xf86LoadSubModule(NULL, "ddc") && xf86LoadSubModule(NULL, "fi1236") && !xf86LoadSubModule(NULL, "theatre"));
}
static void config_tests(struct xddx *p)
{
    unsigned char bytes[12]; pciaddr_t count = 999;
    memset(bytes, 0xcc, sizeof(bytes)); config_reads = config_fail = 0;
    assert(!pci_device_cfg_read(&p->dev, bytes + 1, 3, 8, &count));
    assert(count == 8 && config_reads == 3 && bytes[0] == 0xcc && bytes[9] == 0xcc);
    for (unsigned i = 0; i < 8; i++) assert(bytes[i + 1] == i + 3);
    config_reads = 0; config_fail = 2;
    assert(pci_device_cfg_read(&p->dev, bytes, 1, 8, &count) == 5 && count == 3);
    config_fail = 0;
    assert(pci_device_cfg_read(&p->dev, bytes, 255, 2, &count) == 22 && !count);
    assert(pci_device_cfg_read(&p->dev, NULL, 0, 1, &count) == 22 && !count);
    assert(pci_device_cfg_read(NULL, bytes, 0, 1, &count) == 19 && !count);
    assert(!pci_device_cfg_read(&p->dev, NULL, 256, 0, &count) && !count);
    assert(pci_device_cfg_write(&p->dev, bytes, 0, 8, &count) == 19 && !count && p->config_writes == 1);
}
static void putbits(I2CBusPtr bus, int c, int d)
{
    (void)bus;
    if (c && !scl) { rise++; output = (output << 1) | (unsigned)d; }
    scl = (unsigned)c; sda = (unsigned)d; writes++;
}
static void getbits(I2CBusPtr bus, int *c, int *d)
{
    (void)bus;
    samples++;
    *c = stuck ? 0 : (stretches ? (stretches--, 0) : (int)scl);
    /* ACK samples are the second read of an ACK clock; generic GetByte
     * similarly samples each bit after waiting for SCL. */
    *d = (int)sda;
    if (*c && ack_sample && rise == ack_sample) *d = nack;
    if (*c && input && rise >= 1 && rise <= 8) *d = (input >> (8 - rise)) & 1;
}
static I2CBusPtr bus_create(char *name, int screen)
{
    I2CBusPtr b = xf86CreateI2CBusRec(); assert(b);
    b->BusName = name; b->scrnIndex = screen; b->I2CPutBits = putbits; b->I2CGetBits = getbits;
    return b;
}
static void bus_tests(struct xddx *p)
{
    I2CBusPtr b = bus_create("DDC", 0), other = bus_create("DDC", 0);
    b->RiseFallTime = 0;
    assert(xf86I2CBusInit(b) && b->RiseFallTime > 0);
    assert(!xf86I2CBusInit(other));
    other->scrnIndex = 1; assert(xf86I2CBusInit(other));
    assert(xf86I2CFindBus(0, "DDC") == b);
    I2CBusPtr *array = NULL;
    assert(xf86I2CGetScreenBuses(0, &array) == 1 && array[0] == b); xfree(array);
    refuse = allocation + 1;
    assert(xf86I2CGetScreenBuses(0, &array) == 0 && !array); refuse = 0;
    I2CDevPtr d = xf86CreateI2CDevRec(); assert(d);
    d->DevName = "EDID"; d->SlaveAddr = 0xa0; d->pI2CBus = b;
    assert(xf86I2CDevInit(d)); assert(xf86I2CFindDev(b, 0xa0) == d);
    /* Real upstream byte callbacks: eight MSB-first bits then one ACK. */
    scl = sda = rise = output = 0; ack_sample = 9; nack = FALSE;
    assert(b->I2CPutByte(d, 0xa5)); assert((output >> 1 & 255) == 0xa5 && rise == 9);
    scl = rise = output = 0; nack = TRUE;
    assert(!b->I2CPutByte(d, 0x5a)); nack = FALSE;
    I2CByte byte = 0;
    scl = rise = 0; ack_sample = 0; input = 0x96;
    assert(b->I2CGetByte(d, &byte, TRUE) && byte == 0x96); input = 0;
    scl = rise = samples = 0; stretches = 2;
    assert(b->I2CStart(b, 10) && !stretches);
    stuck = TRUE; samples = 0; unsigned before = delays;
    assert(!b->I2CStart(b, 10)); assert(samples <= 6 && delays - before <= 20); stuck = FALSE;
    assert(writes > 40);
    xf86DestroyI2CDevRec(d, TRUE); assert(!xf86I2CFindDev(b, 0xa0));
    xf86DestroyI2CBusRec(b, TRUE, TRUE); assert(!xf86I2CFindBus(0, "DDC"));
    /* Interleaving instances cannot see each other's bus registrations. */
    struct xddx second = {.sv = &services};
    xddx_current = &second; assert(!xf86I2CFindBus(1, "DDC"));
    I2CBusPtr isolated = bus_create("DDC", 1); assert(xf86I2CBusInit(isolated));
    xddx_free_all(); assert(!second.i2c_buses);
    xddx_current = p; assert(xf86I2CFindBus(1, "DDC") == other);
    xddx_i2c_release(1); assert(!p->i2c_buses);
}
static Bool media_nack, xok_stuck;
static unsigned media_writes, media_reads;
static unsigned char media_packet[16];
static int media_length;
static Bool media_transfer(I2CDevPtr d, I2CByte *w, int nw, I2CByte *r, int nr)
{
    if (media_nack) return FALSE;
    assert(nw >= 0 && nw <= 16 && nr >= 0 && nr <= 16);
    if (nw) { memcpy(media_packet, w, (size_t)nw); media_length = nw; media_writes++; }
    if (nr) {
        memset(r, 2, (size_t)nr); media_reads++;
        if (d->SlaveAddr == MSP3430_ADDR_1 && nw == 3 && nr == 2) {
            r[0] = w[2] == 0x1e ? 1 : 0x1e;
            r[1] = w[2] == 0x1e ? 7 : 0x11;
        } else if (xok_stuck) memset(r, 0, (size_t)nr);
    }
    return TRUE;
}
static void media_tests(struct xddx *p)
{
    I2CBusPtr bus = bus_create("media", 0); bus->I2CWriteRead = media_transfer;
    assert(xf86I2CBusInit(bus));
    unsigned before = live;
    for (unsigned fail = 1; fail <= 2; fail++) {
        refuse = allocation + fail; assert(!Detect_FI1236(bus, FI1236_ADDR_1)); refuse = 0;
        assert(live == before && !bus->FirstDev);
        refuse = allocation + fail; assert(!DetectMSP3430(bus, MSP3430_ADDR_1)); refuse = 0;
        assert(live == before && !bus->FirstDev);
    }
    refuse = allocation + 1; assert(!Detect_tda9885(bus, TDA9885_ADDR_1)); refuse = 0;
    refuse = allocation + 1; assert(!Detect_uda1380(bus, UDA1380_ADDR_1)); refuse = 0;
    media_nack = TRUE;
    assert(!Detect_FI1236(bus, FI1236_ADDR_1)); assert(!DetectMSP3430(bus, MSP3430_ADDR_1));
    assert(!Detect_tda9885(bus, TDA9885_ADDR_1)); assert(!Detect_uda1380(bus, UDA1380_ADDR_1));
    assert(live == before && !bus->FirstDev); media_nack = FALSE;
    UDA1380Ptr u = Detect_uda1380(bus, UDA1380_ADDR_1); assert(u && uda1380_init(u));
    assert(media_length == 3 && media_packet[0] == 3 && media_packet[1] == 0x3f && media_packet[2] == 0x3f);
    uda1380_setvolume(u, 1000); assert(media_packet[1] == 0 && media_packet[2] == 0);
    uda1380_setvolume(u, -1000); assert(media_packet[1] == 47 && media_packet[2] == 47);
    uda1380_mute(u, TRUE); assert(media_packet[1] == 255 && media_packet[2] == 255);
    uda1380_mute(u, FALSE); assert(media_packet[1] == 47 && media_packet[2] == 47);
    media_nack = TRUE; assert(!uda1380_init(u)); media_nack = FALSE;
    uda1380_shutdown(u); assert(media_packet[0] == 2 && !media_packet[1] && !media_packet[2]);
    TDA9885Ptr t = Detect_tda9885(bus, TDA9885_ADDR_1); assert(t && tda9885_init(t));
    t->sound_trap = 1; t->carrier_mode = 1; t->modulation = 2; t->port1 = 1;
    tda9885_setparameters(t); assert(media_length == 4 && media_packet[0] == 0 && media_packet[1] == 0x75);
    tda9885_getstatus(t); assert(t->afc_status == 1 && !t->after_reset);
    t->afc_status = 15; media_nack = TRUE; tda9885_getstatus(t); assert(t->afc_status == 15); media_nack = FALSE;
    MSP3430Ptr m = DetectMSP3430(bus, MSP3430_ADDR_1); assert(m && m->chip_id == 0x71e);
    ResetMSP3430(m); MSP3430SetVolume(m, 90); assert(m->volume == 90 && media_packet[3] == 90);
    MSP3430SetSAP(m, 2); assert(media_packet[0] == 0x12 && media_packet[2] == 8 && media_packet[3] == 2);
    InitMSP3430(m);
    FI1236Ptr f = Detect_FI1236(bus, FI1236_ADDR_1); assert(f);
    unsigned held = live;
    assert(!Detect_FI1236(bus, FI1236_ADDR_1) && live == held);
    assert(!DetectMSP3430(bus, MSP3430_ADDR_1) && live == held);
    assert(!Detect_tda9885(bus, TDA9885_ADDR_1) && live == held);
    assert(!Detect_uda1380(bus, UDA1380_ADDR_1) && live == held);
    clock_us = 0; TUNER_set_frequency(f, 1500);
    assert(f->afc_timer_installed && TUNER_get_afc_hint(f) == TUNER_STILL_TUNING);
    clock_us = 300000; TimerCheck(); assert(!f->afc_timer_installed && TUNER_get_afc_hint(f) == TUNER_TUNED);
    refuse = allocation + 1; TUNER_set_frequency(f, 1600); refuse = 0; assert(!f->afc_timer_installed);
    xok_stuck = TRUE; unsigned old_delays = delays;
    FI1236_set_tuner_type(f, TUNER_TYPE_MT2032);
    assert(p->fault && delays - old_delays <= 500000); p->fault = NULL; xok_stuck = FALSE;
    assert(media_reads && media_writes);
    /* All records/timer closures share instance ownership. Detach before
     * releasing a screen/instance, including the timer's tuner callback. */
    xddx_free_all(); assert(!live && !p->timers && !p->i2c_buses);
}
static void mode_tests(void)
{
    DisplayModePtr m = xf86CVTMode(1024, 768, 60, FALSE, FALSE);
    assert(m && m->Clock == 63500 && m->HTotal == 1328 && m->VTotal == 798);
    assert(m->HSyncStart == 1072 && m->HSyncEnd == 1176 && !strcmp(m->name, "1024x768"));
    DisplayModePtr clone = xf86DuplicateMode(m); assert(clone && clone->name != m->name && xf86ModesEqual(m, clone));
    assert(xf86ModeWidth(m, RR_Rotate_90) == 768 && xf86ModeHeight(m, RR_Rotate_90) == 1024);
    assert(xf86ModeWidth(m, RR_Rotate_0 | RR_Reflect_X) == 1024);
    assert(xf86ModeBandwidth(m, 32) > 100);
    assert(fabs(xf86ModeHSync(m) - m->HSync) < 0.0001);
    assert(fabs(xf86ModeVRefresh(m) - m->VRefresh) < 0.0001);
    clone->Clock++; assert(!xf86ModesEqual(m, clone));
    assert(xf86ModesAdd(m, clone) == m && m->next == clone && clone->prev == m);
    xfree(clone->name); xfree(clone); m->next = NULL;
    xfree(m->name); xfree(m);
    m = xf86CVTMode(1920, 1080, 60, TRUE, FALSE);
    assert(m && m->Clock == 138500 && m->HTotal == 2080 && m->VTotal == 1111);
    xfree(m->name); xfree(m);
    assert(!xf86CVTMode(0, 768, 60, FALSE, FALSE));
    assert(!xf86CVTMode(1024, 1, 60, TRUE, TRUE));
    assert(!xf86CVTMode(1024, 768, NAN, FALSE, FALSE));
    for (unsigned fail = 1; fail <= 2; fail++) {
        unsigned before = live; refuse = allocation + fail;
        assert(!xf86CVTMode(1024, 768, 60, FALSE, FALSE)); assert(live == before); refuse = 0;
    }
    DisplayModeRec unnamed = {.HDisplay = 640, .VDisplay = 480};
    m = xf86DuplicateMode(&unnamed); assert(m && !strcmp(m->name, "640x480"));
    xfree(m->name); xfree(m);
    for (unsigned fail = 1; fail <= 2; fail++) {
        unsigned before = live; refuse = allocation + fail;
        assert(!xf86DuplicateMode(&unnamed) && live == before); refuse = 0;
    }
}
static void checksum(unsigned char *data)
{
    unsigned sum = 0; data[127] = 0;
    for (unsigned i = 0; i < 127; i++) sum += data[i];
    data[127] = (unsigned char)(0u - sum);
}
static unsigned char edid[384];
static unsigned segment, requests, bad_reads, stops;
static Bool transfer(I2CDevPtr d, I2CByte *w, int nw, I2CByte *r, int nr)
{
    assert(nw == 1);
    if (d->SlaveAddr == 0x60) { assert(!nr); segment = w[0]; return TRUE; }
    assert(d->SlaveAddr == 0xa0 && nr == 128);
    unsigned offset = segment * 256 + w[0]; assert(offset + 128 <= sizeof(edid));
    memcpy(r, edid + offset, 128); requests++;
    if (bad_reads) { bad_reads--; r[127] ^= 1; }
    return TRUE;
}
static Bool address(I2CDevPtr d, I2CSlaveAddr addr)
{ (void)d; return addr == 0xa0 || addr == 0x60; }
static void stop(I2CDevPtr d) { (void)d; stops++; segment = 0; }
static unsigned int no_signal(ScrnInfoPtr s) { (void)s; return 0; }
static unsigned ddc1_bit, speed_changes;
static unsigned int serial_edid(ScrnInfoPtr s)
{
    (void)s;
    unsigned at = ddc1_bit++ % (128 * 9), bit = at % 9;
    return bit == 8 ? 1 : (edid[at / 9] >> (7 - bit)) & 1;
}
static void ddc_speed(ScrnInfoPtr s, xf86ddcSpeed speed)
{
    (void)s;
    assert(speed == (speed_changes % 2 ? DDC_SLOW : DDC_FAST)); speed_changes++;
}
static void ddc_tests(void)
{
    ScrnInfoRec screen = {.scrnIndex = 0}; xf86Screens[0] = &screen;
    memcpy(edid, "\000\377\377\377\377\377\377\000", 8);
    edid[8] = 0x10; edid[9] = 0xac; edid[18] = 1; edid[19] = 3; edid[126] = 2;
    edid[128] = 2; edid[129] = 3; edid[130] = 8;
    edid[132] = 0x63; edid[133] = 3; edid[134] = 0x0c;
    edid[256] = 0x70;
    checksum(edid); checksum(edid + 128); checksum(edid + 256);
    for (unsigned fail = 0; fail < 12; fail++) {
        unsigned before = live;
        I2CBusPtr b = bus_create("DDC-complete", 0);
        b->I2CWriteRead = transfer; b->I2CAddress = address; b->I2CStop = stop;
        assert(xf86I2CBusInit(b));
        requests = stops = segment = 0;
        refuse = fail ? allocation + fail : 0;
        xf86MonPtr m = xf86DoEEDID(0, b, TRUE);
        if (!fail) assert(m && m->no_sections == 2 && xf86MonitorIsHDMI(m) && requests == 3);
        if (m) { xfree(m->rawData); xfree(m); }
        refuse = 0;
        xf86DestroyI2CBusRec(b, TRUE, TRUE);
        assert(live == before);
    }
    I2CBusPtr b = bus_create("DDC-retry", 0);
    b->I2CWriteRead = transfer; b->I2CAddress = address; b->I2CStop = stop;
    assert(xf86I2CBusInit(b)); requests = 0; bad_reads = 2;
    xf86MonPtr m = xf86DoEDID_DDC2(0, b);
    assert(m && requests == 3 && !(m->flags & EDID_COMPLETE_RAWDATA));
    xfree(m->rawData); xfree(m);
    requests = 0; bad_reads = 100;
    assert(!xf86DoEDID_DDC2(0, b) && requests <= 4); bad_reads = 0;
    xf86DestroyI2CBusRec(b, TRUE, TRUE);
    unsigned before = live;
    assert(!xf86DoEDID_DDC1(0, NULL, no_signal) && live == before);
    for (unsigned fail = 0; fail < 12; fail++) {
        ddc1_bit = speed_changes = 0;
        refuse = fail ? allocation + fail : 0;
        m = xf86DoEDID_DDC1(0, ddc_speed, serial_edid);
        if (!fail) assert(m && !strcmp(m->vendor.name, "DEL"));
        if (m) { xfree(m->rawData); xfree(m); }
        refuse = 0;
        assert(live == before && !(speed_changes & 1));
    }
    edid[127] ^= 1; ddc1_bit = speed_changes = 0;
    assert(!xf86DoEDID_DDC1(0, ddc_speed, serial_edid) && live == before);
    edid[127] ^= 1;
    /* A checksum-valid stream with no EDID header exercises resort refusal. */
    memset(edid, 0, 8); checksum(edid); ddc1_bit = speed_changes = 0;
    assert(!xf86DoEDID_DDC1(0, ddc_speed, serial_edid) && live == before);
    xf86Screens[0] = NULL;
}
static void edid_tests(void)
{
    unsigned char data[256] = {0};
    data[8] = 0x10; data[9] = 0xac; /* DEL */
    data[18] = 1; data[19] = 3; data[21] = 34; data[22] = 27; data[23] = 120;
    xf86MonPtr m = xf86InterpretEDID(0, data);
    assert(m && !strcmp(m->vendor.name, "DEL") && m->features.hsize == 34 && m->features.vsize == 27);
    assert(!xf86MonitorIsHDMI(m));
    m->no_sections = 1; m->flags |= EDID_COMPLETE_RAWDATA;
    data[128] = 2; data[129] = 3; data[130] = 8;
    data[132] = 0x63; data[133] = 3; data[134] = 0x0c; data[135] = 0;
    assert(xf86MonitorIsHDMI(m));
    data[130] = 255; assert(!xf86MonitorIsHDMI(m));
    data[130] = 5; data[132] = 0x60; assert(!xf86MonitorIsHDMI(m));
    data[132] = 0x63; assert(!xf86MonitorIsHDMI(m));
    xfree(m);
    data[18] = 9; assert(!xf86InterpretEDID(0, data));
    refuse = allocation + 1; assert(!xf86InterpretEDID(0, data)); refuse = 0;
}
int main(void)
{
    struct xddx p = {.sv = &services}; xddx_current = &p;
    entity_tests(&p); crtc_tests(&p); pixmap_tests(&p); property_tests(); output_tests(); edid_mode_tests(); edid_ownership_tests(); randr_record_tests(); timer_tests(&p); loader_tests();
    bus_tests(&p); media_tests(&p); mode_tests(); edid_tests(); ddc_tests(); config_tests(&p);
    xddx_free_all(); assert(!live && !p.i2c_buses); xddx_current = NULL;
    puts("xddx extended: PASS (entity/CRTC/output/OOM/isolation/teardown, DPMS ordering, RandR properties/metadata/pending/append/prepend/refusal/OOM, EDID DMT/detailed/established/GTF/CVT/quirks/atomic OOM, scratch pixmap/FB access, timers/wrap/repeat/owner, loader/version refusal, media detection/NACK/OOM/packets/XOK timeout, I2C bytes/ACK/NACK/stretch/timeout, CVT, EDID/HDMI bounds, E-DDC segments/retry/OOM, DDC1 stream/retry/OOM/header refusal)");
    return 0;
}
