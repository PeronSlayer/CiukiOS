/* Real pinned initial configuration, callbacks and every allocation refusal.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86Modes.h"
#include "xf86DDC.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx instance;
static unsigned live, allocations, refuse, events, fault_event, mutation, scans, validations;
static Bool defaults, bad_mode, no_modes, reject_modes, owner_change, cyclic, large_cycle;
static xf86OutputStatus statuses[2];
static void *allocate(void *ctx, unsigned long size)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long size)
{ (void)ctx; (void)size; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static void event(xf86OutputPtr output)
{
    assert(!instance.fault);
    if (++events == fault_event) instance.fault = "injected";
    if (owner_change) instance.alloc_owner = 99;
    if (mutation == 1) xf86OutputDestroy(output);
    if (mutation == 2) xf86CrtcDestroy(XF86_CRTC_CONFIG_PTR(output->scrn)->crtc[0]);
    if (mutation == 3) xddx_free_all();
    if (mutation == 4) xddx_free_owner(7);
    if (mutation == 5) assert(!xf86InitialConfiguration(output->scrn, FALSE));
    if (mutation == 6) assert(!xf86OutputCreate(output->scrn, output->funcs, "forbidden"));
}
static xf86OutputStatus detect(xf86OutputPtr output)
{ event(output); return statuses[(unsigned long)output->driver_private]; }
static DisplayModeRec modes[] = {
    {.name = "800x600", .Clock = 40000, .HDisplay = 800, .HSyncStart = 840, .HSyncEnd = 968, .HTotal = 1056,
     .VDisplay = 600, .VSyncStart = 601, .VSyncEnd = 605, .VTotal = 628, .type = M_T_DRIVER | M_T_PREFERRED},
    {.name = "640x480", .Clock = 25175, .HDisplay = 640, .HSyncStart = 656, .HSyncEnd = 752, .HTotal = 800,
     .VDisplay = 480, .VSyncStart = 490, .VSyncEnd = 492, .VTotal = 525, .type = M_T_DRIVER}
};
static DisplayModePtr get_modes(xf86OutputPtr output)
{
    event(output); scans++;
    if (no_modes) return NULL;
    if (large_cycle) {
        DisplayModePtr head = NULL, tail = NULL, entry = NULL;
        for (unsigned n = 0; n < 700; n++) {
            DisplayModePtr m = xf86DuplicateMode(&modes[0]); assert(m);
            if (tail) tail->next = m; else head = m;
            m->prev = tail; tail = m;
            if (n == 100) entry = m;
        }
        tail->next = entry;
        return head;
    }
    DisplayModePtr a = xf86DuplicateMode(&modes[0]);
    DisplayModePtr b = xf86DuplicateMode(&modes[1]);
    DisplayModePtr result = xf86ModesAdd(a, b);
    if (cyclic && result) { DisplayModePtr end = result; while (end->next) end = end->next; end->next = result; }
    if (bad_mode && result) result->HSyncStart = 0;
    return result;
}
static int valid(xf86OutputPtr output, DisplayModePtr mode)
{ (void)mode; event(output); validations++; return reject_modes ? MODE_BAD : MODE_OK; }
static void gamma(xf86CrtcPtr c, CARD16 *r, CARD16 *g, CARD16 *b, int size)
{ (void)c; (void)r; (void)g; (void)b; (void)size; assert(!"discovery must not program gamma"); }
static const xf86OutputFuncsRec of = {.detect = detect, .get_modes = get_modes, .mode_valid = valid};
static const xf86CrtcFuncsRec cf = {.gamma_set = gamma};
static DevUnion privates[XDDX_SCRN_PRIVATES];
static ScreenRec screen;
static ScrnInfoRec scrn;
static DispRec display;
static MonRec monitor;
static xf86CrtcConfigPtr cfg;
static void setup(unsigned outputs)
{
    assert(!live);
    memset(&instance, 0, sizeof(instance)); instance.sv = &sv; instance.alloc_owner = 7; xddx_current = &instance;
    memset(privates, 0, sizeof(privates)); memset(&display, 0, sizeof(display));
    memset(&screen, 0, sizeof(screen)); memset(&monitor, 0, sizeof(monitor));
    scrn = (ScrnInfoRec){.privates = privates, .pScreen = &screen, .display = &display, .monitor = &monitor};
    xf86Screens[0] = &scrn; instance.screens[0].used = TRUE; instance.screens[0].scrn = &scrn;
    events = fault_event = mutation = scans = validations = 0;
    no_modes = bad_mode = reject_modes = owner_change = cyclic = large_cycle = FALSE;
    statuses[0] = statuses[1] = XF86OutputStatusConnected;
    xf86CrtcConfigInit(&scrn, NULL); cfg = XF86_CRTC_CONFIG_PTR(&scrn); assert(cfg);
    xf86CrtcSetSizeRange(&scrn, 320, 200, 2048, 2048);
    for (unsigned c = 0; c < 2; c++) assert(xf86CrtcCreate(&scrn, &cf));
    for (unsigned o = 0; o < outputs; o++) {
        xf86OutputPtr output = xf86OutputCreate(&scrn, &of, o ? "VGA" : "LVDS"); assert(output);
        output->driver_private = (pointer)(unsigned long)o;
        output->possible_crtcs = 1 << o;
        output->possible_clones = 3;
        output->mm_width = 300; output->mm_height = 225;
        if (!defaults) { output->MonInfo = xcalloc(1, sizeof(xf86Monitor)); assert(output->MonInfo); }
    }
}
static void cleanup(void)
{
    refuse = 0; instance.fault = NULL;
    while (cfg->num_output) xf86OutputDestroy(cfg->output[0]);
    while (cfg->num_crtc) xf86CrtcDestroy(cfg->crtc[0]);
    xddx_free_all(); assert(!live); xddx_current = NULL;
}
static void option(unsigned o, const char *name, const char *value)
{
    for (OptionInfoPtr p = cfg->output[o]->options; p->name; p++) {
        if (strcmp(p->name, name)) continue;
        p->value.str = (char *)value; p->found = TRUE; return;
    }
    assert(!"unknown option");
}
static void check_config(void)
{
    assert(scrn.currentMode && scrn.currentMode->HDisplay == 800 && scrn.currentMode->VDisplay == 600);
    assert(scrn.modes && scrn.modes->prev->next == scrn.modes);
    for (int c = 0; c < cfg->num_output; c++) {
        xf86CrtcPtr crtc = cfg->crtc[c];
        assert(crtc->enabled && !crtc->active && crtc->desiredMode.HDisplay == 800 && crtc->desiredMode.VDisplay == 600);
        assert(cfg->output[c]->crtc == crtc);
        for (int i = 0; i < 256; i++) assert(crtc->gamma_red[i] == i * 256 && crtc->gamma_green[i] == i * 256);
    }
    assert(!instance.fault && !instance.discovery_dispatch && instance.alloc_owner == 7);
}
int main(void)
{
    setup(2); assert(xf86InitialConfiguration(&scrn, FALSE)); check_config();
    assert(scrn.virtualX == 800 && scrn.virtualY == 800); /* pinned non-growing square limit */
    assert(scans == 2 && validations == 4); cleanup();
    setup(2); assert(xf86InitialConfiguration(&scrn, TRUE)); check_config();
    assert(scrn.virtualX == 800 && scrn.virtualY == 600 && cfg->maxWidth == 2048); cleanup();
    setup(2); option(1, "RightOf", "LVDS"); assert(xf86InitialConfiguration(&scrn, TRUE));
    assert(cfg->crtc[1]->desiredX == 800 && scrn.virtualX == 1600); check_config(); cleanup();
    setup(2); option(1, "LeftOf", "LVDS"); assert(xf86InitialConfiguration(&scrn, TRUE));
    assert(cfg->crtc[0]->desiredX == 800 && cfg->crtc[1]->desiredX == 0); cleanup();
    setup(1); option(0, "PreferredMode", "640x480"); assert(xf86InitialConfiguration(&scrn, TRUE));
    assert(scrn.currentMode->HDisplay == 640); cleanup();
    setup(1); statuses[0] = XF86OutputStatusUnknown; assert(xf86InitialConfiguration(&scrn, TRUE)); cleanup();
    setup(1); statuses[0] = XF86OutputStatusDisconnected; assert(!xf86InitialConfiguration(&scrn, TRUE));
    assert(!scrn.modes && !cfg->crtc[0]->enabled); cleanup();
    setup(1); no_modes = TRUE; assert(!xf86InitialConfiguration(&scrn, TRUE)); cleanup();
    setup(1); reject_modes = TRUE; assert(!xf86InitialConfiguration(&scrn, TRUE)); cleanup();
    setup(1); bad_mode = TRUE; assert(!xf86InitialConfiguration(&scrn, TRUE)); assert(instance.fault); cleanup();
    setup(1); cyclic = TRUE; assert(!xf86InitialConfiguration(&scrn, TRUE)); assert(instance.fault); cleanup();
    setup(1); large_cycle = TRUE; unsigned held_cycle = live;
    assert(!xf86InitialConfiguration(&scrn, TRUE) && instance.fault && live == held_cycle); cleanup();
    setup(2); cfg->output[1]->possible_crtcs = 1; cfg->output[0]->possible_clones = cfg->output[1]->possible_clones = 3;
    assert(xf86InitialConfiguration(&scrn, TRUE)); assert(cfg->output[0]->crtc == cfg->output[1]->crtc); cleanup();
    setup(1); display.virtualX = 640; display.virtualY = 480;
    assert(xf86InitialConfiguration(&scrn, FALSE)); assert(scrn.currentMode->HDisplay == 640); cleanup();
    setup(1); display.virtualX = 1024; display.virtualY = 768;
    assert(xf86InitialConfiguration(&scrn, FALSE)); assert(scrn.virtualX == 1024 && scrn.virtualY == 768); cleanup();
    setup(2); option(1, "RightOf", "LVDS"); display.virtualX = 800; display.virtualY = 600;
    assert(!xf86InitialConfiguration(&scrn, FALSE)); assert(!scrn.modes && !cfg->crtc[0]->enabled); cleanup();
    setup(1); owner_change = TRUE; assert(xf86InitialConfiguration(&scrn, TRUE)); check_config(); cleanup();
    for (unsigned m = 1; m <= 6; m++) {
        setup(1); unsigned before = live; mutation = m;
        assert(!xf86InitialConfiguration(&scrn, TRUE));
        assert(instance.fault && events == 1 && live == before && !instance.discovery_dispatch); cleanup();
    }
    for (unsigned n = 1; n <= 8; n++) {
        setup(2); unsigned before = live; fault_event = n;
        assert(!xf86InitialConfiguration(&scrn, TRUE));
        assert(instance.fault && events == n && live == before && !instance.discovery_dispatch); cleanup();
    }
    unsigned total_sweeps = 0;
    for (unsigned def = 0; def < 2; def++) {
        defaults = def;
        setup(2); unsigned start = allocations;
        assert(xf86InitialConfiguration(&scrn, TRUE)); unsigned count = allocations - start; cleanup();
        for (unsigned n = 1; n <= count; n++) {
            setup(2); assert(xf86InitialConfiguration(&scrn, TRUE));
            DisplayModePtr old = scrn.modes, probe = cfg->output[0]->probed_modes;
            OptionInfoPtr options = cfg->options; unsigned before = live;
            /* Initial config may be repeated only while CRTC hardware is inactive. */
            cfg->crtc[0]->gamma_red[17] = 42;
            refuse = allocations + n;
            assert(!xf86InitialConfiguration(&scrn, TRUE)); refuse = 0;
            assert(scrn.modes == old && cfg->output[0]->probed_modes == probe && cfg->options == options);
            assert(cfg->crtc[0]->gamma_red[17] == 42 && cfg->crtc[0]->enabled && live == before);
            assert(!instance.discovery_dispatch && instance.alloc_owner == 7);
            cleanup(); total_sweeps++;
        }
    }
    defaults = FALSE;
    setup(1); assert(xf86InitialConfiguration(&scrn, TRUE));
    scrn.bitsPerPixel = 32; scrn.depth = 24;
    DGAFunctionRec funcs = {0};
    cfg->dga_modes = xcalloc(1, sizeof(DGAModeRec)); assert(cfg->dga_modes);
    cfg->dga_nmode = 1;
    assert(DGAInit(&screen, &funcs, cfg->dga_modes, 1) && DGAAvailable(0));
    DGAModePtr original = cfg->dga_modes; unsigned held = live;
    refuse = allocations + 1; assert(!_xf86_di_dga_reinit_internal(&screen)); refuse = 0;
    assert(cfg->dga_modes == original && instance.screens[0].dga_modes == original && held == live);
    assert(_xf86_di_dga_reinit_internal(&screen));
    assert(cfg->dga_nmode == 2 && cfg->dga_modes[0].viewportWidth == 800 && cfg->dga_modes[0].bytesPerScanline == 3200);
    assert(instance.screens[0].dga_modes == cfg->dga_modes && cfg->dga_modes[0].depth == 24);
    assert(cfg->dga_modes[1].viewportWidth == 640 && cfg->dga_modes[1].bytesPerScanline == 2560);
    assert(xf86DiDGAInit(&screen, 0) && xf86DiDGAReInit(&screen));
    assert(!xf86InitialConfiguration(&scrn, TRUE)); /* native DGA is already published */
    cleanup();
    setup(1); xf86ProbeOutputModes(&scrn, 2048, 2048); assert(cfg->output[0]->probed_modes && !scrn.modes);
    DisplayModePtr previous = cfg->output[0]->probed_modes; unsigned before = live;
    refuse = allocations + 2; xf86ProbeOutputModes(&scrn, 2048, 2048); refuse = 0;
    assert(previous == cfg->output[0]->probed_modes && live == before); cleanup();
    setup(1); option(0, "Position", "2147483647 2147483647");
    assert(!xf86InitialConfiguration(&scrn, TRUE) && !events); cleanup();
    setup(1); option(0, "Rotate", "left"); assert(!xf86InitialConfiguration(&scrn, TRUE) && !events); cleanup();
    setup(1); option(0, "Panning", "800x600"); assert(!xf86InitialConfiguration(&scrn, TRUE) && !events); cleanup();
    setup(1); cfg->crtc[0]->active = TRUE; assert(!xf86InitialConfiguration(&scrn, TRUE) && !events); cleanup();
    printf("initial configuration: pinned discovery/selection/routes/gamma, %u allocation refusals, callback faults and teardown pass\n", total_sweeps);
    return 0;
}
