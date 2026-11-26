/* Native CRTC screen resource lifetime. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include "X11/Xatom.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static struct xddx instance;
static unsigned live, allocations, refuse, parent_calls, output_calls, close_calls;
static Bool parent_accept = TRUE, resource_fault, pending_fault, install_property = TRUE;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static Bool parent_resources(ScreenPtr s) { assert(s->randr_private); parent_calls++; return parent_accept; }
static Bool parent_close(int index, ScreenPtr s)
{ assert(index == 0 && !s->randr_private && s->CreateScreenResources == parent_resources); close_calls++; return TRUE; }
static void output_resources(xf86OutputPtr o)
{
    assert(parent_calls && o->randr_output); output_calls++;
    if (resource_fault) instance.fault = "injected";
    if (!install_property) return;
    INT32 range[] = {0, 100}; CARD32 value = 42;
    if (RRConfigureOutputProperty(o->randr_output, 1, TRUE, TRUE, FALSE, 2, range) != Success) return;
    (void)RRChangeOutputProperty(o->randr_output, 1, XA_INTEGER, 32, PropModeReplace, 1, &value, TRUE, TRUE);
}
static void gamma(xf86CrtcPtr c, CARD16 *r, CARD16 *g, CARD16 *b, int n)
{ (void)c; assert(n == 256 && r[17] == 17 && g[128] == 128 && b[255] == 255); }
static const xf86CrtcFuncsRec cf = {.gamma_set = gamma};
static Bool set_property(xf86OutputPtr o, Atom atom, RRPropertyValuePtr value)
{ assert(o && atom && value); if (pending_fault) instance.fault = "pending_injected"; return TRUE; }
static const xf86OutputFuncsRec of = {.create_resources = output_resources, .set_property = set_property};
int main(void)
{
    static const xf86CrtcConfigFuncsRec config_funcs = {0};
    instance.sv = &sv; xddx_current = &instance;
    ScreenRec screen = {.CloseScreen = parent_close, .CreateScreenResources = parent_resources};
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0};
    ScrnInfoRec scrn = {.pScreen = &screen, .privates = privates, .vtSema = TRUE};
    xf86Screens[0] = &scrn;
    xf86CrtcConfigInit(&scrn, &config_funcs); xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    xf86CrtcPtr c = xf86CrtcCreate(&scrn, &cf); assert(c);
    xf86OutputPtr output = xf86OutputCreate(&scrn, &of, "native"); assert(output); output->crtc = c;
    cfg->compat_output = 0;
    unsigned held = live;
    for (unsigned fail = 1; fail <= 6; fail++) {
        refuse = allocations + fail; assert(!xf86CrtcScreenInit(&screen)); refuse = 0;
        assert(!screen.randr_private && !c->randr_crtc && !output->randr_output && live == held);
        assert(screen.CloseScreen == parent_close && screen.CreateScreenResources == parent_resources);
    }
    assert(xf86CrtcScreenInit(&screen));
    struct xddx_randr *state = screen.randr_private;
    assert(state->owned && state->numOutputs == 1 && state->numCrtcs == 1);
    assert(state->crtcs[0] == c->randr_crtc && state->outputs[0] == output->randr_output);
    assert(!xf86CrtcScreenInit(&screen));
    assert(!xf86OutputCreate(&scrn, &of, "late") && !xf86CrtcCreate(&scrn, &cf));
    unsigned property_allocations = allocations;
    assert(!state->resources_ready && screen.CreateScreenResources(&screen));
    property_allocations = allocations - property_allocations;
    assert(property_allocations > 0);
    assert(parent_calls == 1 && output_calls == 1 && state->resources_ready);
    assert(output->randr_output->crtc == c->randr_crtc);
    output->crtc = NULL; xddx_randr_notify(&scrn); assert(!output->randr_output->crtc);
    output->crtc = c; xddx_randr_notify(&scrn); assert(output->randr_output->crtc == c->randr_crtc);
    RRPropertyPtr prop = RRQueryOutputProperty(output->randr_output, 1);
    assert(prop && prop->current.size == 1 && *(CARD32 *)prop->current.data == 42);
    assert(screen.CreateScreenResources(&screen) && parent_calls == 1 && output_calls == 1);
    CARD16 values[256]; for (unsigned i = 0; i < 256; i++) values[i] = i;
    c->active = TRUE; assert(RRCrtcGammaSet(c->randr_crtc, values, values, values));
    assert(c->randr_crtc->gammaRed != c->gamma_red && c->gamma_red[17] == 17);
    assert(screen.CloseScreen(0, &screen) && close_calls == 1 && !instance.randr_screens && live == held);
    assert(!c->randr_crtc && !output->randr_output);
    /* Parent refusal, driver fault and every nested property allocation abort
     * publication, restore both wrappers and reclaim all property records. */
    parent_accept = FALSE; assert(xf86CrtcScreenInit(&screen));
    unsigned calls = output_calls;
    assert(!screen.CreateScreenResources(&screen) && calls == output_calls && live == held);
    parent_accept = TRUE; resource_fault = TRUE; assert(xf86CrtcScreenInit(&screen));
    assert(!screen.CreateScreenResources(&screen) && !screen.randr_private && live == held);
    instance.fault = NULL; resource_fault = FALSE;
    pending_fault = TRUE; assert(xf86CrtcScreenInit(&screen));
    assert(!screen.CreateScreenResources(&screen) && !screen.randr_private && live == held);
    instance.fault = NULL; pending_fault = FALSE;
    for (unsigned fail = 1; fail <= property_allocations; fail++) {
        assert(xf86CrtcScreenInit(&screen)); refuse = allocations + fail;
        assert(!screen.CreateScreenResources(&screen)); refuse = 0;
        assert(live == held && !screen.randr_private && !c->randr_crtc && !output->randr_output);
    }
    /* Destroy detaches before native records can become stale. */
    assert(xf86CrtcScreenInit(&screen)); xf86OutputDestroy(output);
    assert(!screen.randr_private && !c->randr_crtc);
    output = xf86OutputCreate(&scrn, &of, "replacement"); assert(output); output->crtc = c;
    assert(xf86CrtcScreenInit(&screen)); xf86CrtcDestroy(c);
    assert(!screen.randr_private && !output->randr_output);
    xf86OutputDestroy(output); xfree(cfg->output); xfree(cfg->crtc); xfree(cfg); assert(!live);
    /* Owner teardown is independent of the native screen cache and runs before
     * the owner heap even when ScreenInit never reached CloseScreen. */
    privates[xf86CrtcConfigPrivateIndex].ptr = NULL; instance.alloc_owner = 7;
    xf86CrtcConfigInit(&scrn, &config_funcs); cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    c = xf86CrtcCreate(&scrn, &cf); output = xf86OutputCreate(&scrn, &of, "owner"); assert(c && output);
    assert(xf86CrtcScreenInit(&screen)); xddx_randr_release(6); assert(screen.randr_private);
    xddx_free_owner(7); assert(!screen.randr_private && !instance.randr_screens && !live);
    privates[xf86CrtcConfigPrivateIndex].ptr = NULL; instance.alloc_owner = 0;
    xf86CrtcConfigInit(&scrn, &config_funcs); cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    c = xf86CrtcCreate(&scrn, &cf); output = xf86OutputCreate(&scrn, &of, "all"); assert(c && output);
    assert(xf86CrtcScreenInit(&screen)); xddx_free_all();
    assert(!screen.randr_private && !instance.randr_screens && !live);
    struct xddx_randr borrowed; assert(xddx_randr_init(&screen, &borrowed));
    xddx_randr_detach(&screen); assert(!screen.randr_private && !live);
    puts("xddx native RandR: PASS (transactional screen setup, properties, gamma, wrappers, OOM, fault, destroy, owner/all cleanup)");
    return 0;
}
