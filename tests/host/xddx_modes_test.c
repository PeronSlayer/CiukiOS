/* Pinned CRTC mode dispatch with native fault/ownership guards. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx instance;
static unsigned live, allocations, refuse, events[128], count, fail_event, reject_event;
static Bool lock_needed = TRUE, major_accept = TRUE;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static void event(unsigned e)
{ assert(count < 128); events[count++] = e; if (fail_event == count) instance.fault = "injected"; }
static Bool lock_crtc(xf86CrtcPtr c) { (void)c; event(1); return lock_needed; }
static void unlock_crtc(xf86CrtcPtr c) { (void)c; event(11); }
static Bool fix_output(xf86OutputPtr o, DisplayModePtr m, DisplayModePtr a)
{ (void)o; assert(m != a); event(2); a->Clock += 1; return reject_event != count; }
static Bool fix_crtc(xf86CrtcPtr c, DisplayModePtr m, DisplayModePtr a)
{ (void)c; assert(a->Clock == m->Clock + 1); event(3); a->Clock += 1; return reject_event != count; }
static void prepare_output(xf86OutputPtr o) { (void)o; event(4); }
static void prepare_crtc(xf86CrtcPtr c) { (void)c; event(5); }
static void set_crtc(xf86CrtcPtr c, DisplayModePtr m, DisplayModePtr a, int x, int y)
{ assert(c->mode.HDisplay == m->HDisplay && a->Clock == m->Clock + 2 && x == c->x && y == c->y); event(6); }
static void set_output(xf86OutputPtr o, DisplayModePtr m, DisplayModePtr a)
{ (void)o; assert(a->Clock == m->Clock + 2); event(7); }
static void gamma_crtc(xf86CrtcPtr c, CARD16 *r, CARD16 *g, CARD16 *b, int n)
{ (void)c; assert(n == 256 && r[0] == 0 && r[255] == 65280 && g[17] == 17 * 256 && b[83] == 83 * 256); event(8); }
static void commit_crtc(xf86CrtcPtr c) { (void)c; event(9); }
static void commit_output(xf86OutputPtr o) { (void)o; event(10); }
static void power_crtc(xf86CrtcPtr c, int m) { (void)c; assert(m == DPMSModeOff); event(13); }
static void power_output(xf86OutputPtr o, int m) { (void)o; assert(m == DPMSModeOff); event(12); }
static Bool major_crtc(xf86CrtcPtr c, DisplayModePtr m, Rotation r, int x, int y)
{ assert(c->x == x && c->y == y && c->mode.Clock == m->Clock && r == RR_Rotate_0); event(14); return major_accept; }
static unsigned notifications;
static void notify(ScreenPtr s) { assert(s); notifications++; }
static const xf86CrtcFuncsRec cf = {.lock = lock_crtc, .unlock = unlock_crtc, .mode_fixup = fix_crtc,
    .prepare = prepare_crtc, .mode_set = set_crtc, .gamma_set = gamma_crtc, .commit = commit_crtc, .dpms = power_crtc};
static const xf86OutputFuncsRec of = {.mode_fixup = fix_output, .prepare = prepare_output,
    .mode_set = set_output, .commit = commit_output, .dpms = power_output};
static DisplayModeRec old = {.name = "old", .Clock = 25000, .HDisplay = 640, .VDisplay = 480, .CrtcHDisplay = 640};
static DisplayModeRec wanted = {.name = "wanted", .Clock = 40000, .HDisplay = 800, .VDisplay = 600, .CrtcHDisplay = 800};
static void reset(xf86CrtcPtr c)
{
    instance.fault = NULL; count = fail_event = reject_event = 0;
    c->mode = old; c->active = FALSE; c->enabled = TRUE; c->x = 5; c->y = 7;
    c->desiredMode = wanted; c->desiredX = 10; c->desiredY = 20;
    c->desiredRotation = RR_Rotate_0; c->desiredTransformPresent = FALSE;
}
static void check_old(xf86CrtcPtr c)
{ assert(!memcmp(&c->mode, &old, sizeof(old)) && c->x == 5 && c->y == 7 && !c->active && c->enabled); }
static void transform_tests(void)
{
    RRTransformRec a, b; RRTransformInit(&a); RRTransformInit(&b);
    xFixed values[] = {1, 2};
    assert(RRTransformEqual(&a, NULL) && RRTransformCopy(&b, NULL));
    a.transform.matrix[0][0] = 2 * 65536;
    assert(RRTransformSetFilter(&a, NULL, values, 2, 3, 4));
    assert(!RRTransformEqual(&a, &b));
    refuse = allocations + 1; assert(!RRTransformCopy(&b, &a)); refuse = 0;
    assert(!b.params && b.nparams == 0 && b.transform.matrix[0][0] == 65536);
    assert(RRTransformCopy(&b, &a) && b.params != a.params && RRTransformEqual(&a, &b));
    assert(RRTransformCopy(&a, &a) && a.params[1] == 2);
    assert(!RRTransformSetFilter(&a, NULL, NULL, 1, 0, 0));
    assert(!RRTransformSetFilter(&a, NULL, values, -1, 0, 0));
    assert(!RRTransformSetFilter(&a, NULL, values, 65537, 0, 0));
    RRTransformFini(&a); RRTransformFini(&a); RRTransformFini(&b);
    assert(live == 0);
}
int main(void)
{
    instance.sv = &sv; xddx_current = &instance; transform_tests();
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0};
    ScreenRec screen = {0};
    ScrnInfoRec scrn = {.privates = privates, .vtSema = TRUE, .virtualX = 1600, .virtualY = 1200, .pScreen = &screen};
    xf86CrtcConfigInit(&scrn, NULL); xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    cfg->xf86_crtc_notify = notify;
    xf86CrtcPtr c = xf86CrtcCreate(&scrn, &cf); assert(c);
    xf86OutputPtr output = xf86OutputCreate(&scrn, &of, "native"); assert(output); output->crtc = c;
    output->probed_modes = xf86DuplicateMode(&wanted); assert(output->probed_modes);
    unsigned held = live;
    for (unsigned n = 1; n <= 2; n++) {
        reset(c); refuse = allocations + n;
        assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 10, 20)); refuse = 0;
        check_old(c); assert(!count && !instance.fault && held == live);
    }
    for (unsigned e = 1; e <= 11; e++) {
        reset(c); fail_event = e;
        assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 10, 20));
        check_old(c); assert(instance.fault && held == live);
        assert(count == (e == 11 ? 11 : e + 1) && events[count - 1] == 11);
        unsigned after = count; assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 10, 20) && count == after);
    }
    for (unsigned e = 2; e <= 3; e++) {
        reset(c); reject_event = e;
        assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 10, 20));
        check_old(c); assert(count == e + 1 && !instance.fault && held == live);
    }
    reset(c); scrn.vtSema = FALSE; assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0));
    xf86DisableUnusedFunctions(&scrn); assert(!count);
    scrn.vtSema = TRUE;
    assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_90, 0, 0));
    RRTransformRec transform; RRTransformInit(&transform);
    assert(!xf86CrtcSetModeTransform(c, &wanted, RR_Rotate_0, &transform, 0, 0));
    assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 1600, 0));
    assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, -1, 0));
    xf86CrtcFuncsRec incomplete = cf; incomplete.mode_set = NULL; c->funcs = &incomplete;
    assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0)); c->funcs = &cf;
    assert(!count); check_old(c);
    assert(xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 10, 20));
    assert(count == 11 && c->active && c->x == 10 && c->y == 20 && c->mode.Clock == wanted.Clock);
    for (unsigned i = 0; i < 11; i++) assert(events[i] == i + 1);
    reset(c); c->active = TRUE; lock_needed = FALSE;
    assert(xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0)); assert(count == 9);
    for (unsigned i = 0; i < count; i++) assert(events[i] != 8 && events[i] != 11);
    lock_needed = TRUE;
    xf86CrtcFuncsRec major = {.dpms = power_crtc, .set_mode_major = major_crtc};
    c->funcs = &major;
    for (unsigned n = 1; n <= 2; n++) {
        reset(c); refuse = allocations + n;
        assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0)); refuse = 0;
        check_old(c); assert(!count && !instance.fault && held == live);
    }
    reset(c); c->funcs = &major; major_accept = FALSE;
    assert(!xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0)); check_old(c);
    assert(count == 1 && events[0] == 14 && instance.fault);
    reset(c); major_accept = TRUE;
    assert(xf86CrtcSetMode(c, &wanted, RR_Rotate_0, 0, 0) && count == 1 && c->active);
    c->funcs = &cf;
    for (unsigned e = 1; e <= 13; e++) {
        reset(c); fail_event = e;
        assert(!xf86SetDesiredModes(&scrn)); check_old(c); assert(instance.fault && held == live);
    }
    reset(c); refuse = allocations + 1;
    assert(!xf86SetDesiredModes(&scrn)); refuse = 0; check_old(c); assert(!count && held == live);
    reset(c); c->desiredMode.CrtcHDisplay = 0;
    assert(!xf86SetDesiredModes(&scrn) && !count && !instance.fault);
    reset(c); assert(xf86SetDesiredModes(&scrn) && c->x == 10 && c->y == 20 && c->active);
    reset(c); assert(xf86SetSingleMode(&scrn, &wanted, RR_Rotate_0));
    assert(c->desiredMode.HDisplay == 800 && c->desiredX == 0 && notifications);
    reset(c); reject_event = 3;
    assert(!xf86SetSingleMode(&scrn, &wanted, RR_Rotate_0)); check_old(c); assert(!instance.fault);
    /* Clone detachment must roll back when the shared CRTC subsequently fails. */
    xf86OutputPtr clone = xf86OutputCreate(&scrn, &of, "clone"); assert(clone); clone->crtc = c;
    reset(c); reject_event = 3;
    assert(!xf86SetSingleMode(&scrn, &wanted, RR_Rotate_0)); check_old(c); assert(clone->crtc == c);
    xf86OutputDestroy(clone);
    /* Two CRTCs: a failure after the first commit restores both software
     * records and quarantines hardware; it does not claim hardware rollback. */
    xf86CrtcPtr second = xf86CrtcCreate(&scrn, &cf); assert(second);
    xf86OutputPtr second_output = xf86OutputCreate(&scrn, &of, "second"); assert(second_output);
    second_output->crtc = second; reset(second); reset(c); fail_event = 16;
    assert(!xf86SetDesiredModes(&scrn)); check_old(c); check_old(second); assert(instance.fault);
    instance.fault = NULL; xf86OutputDestroy(second_output); xf86CrtcDestroy(second);
    assert(live == held);
    xf86OutputDestroy(output); xf86CrtcDestroy(c); xfree(cfg->output); xfree(cfg->crtc); xfree(cfg);
    assert(!live); puts("xddx mode dispatch: PASS (callback order, every fault, OOM, VT, clones, two CRTCs, transforms)");
    return 0;
}
