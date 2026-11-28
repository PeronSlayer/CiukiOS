/* Native binding of pinned CRTC screen/resource lifetime, not an X endpoint.
 * Algorithms/order: xorg-server 1.7.7 xf86Crtc.c/xf86RandR12.c.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include "xddx_edid.h"
#include <string.h>

static Bool native_close(int, ScreenPtr);
static Bool native_resources(ScreenPtr);

void xddx_randr_notify(ScrnInfoPtr scrn)
{
    struct xddx_randr *state = scrn && scrn->pScreen ? scrn->pScreen->randr_private : NULL;
    if (!state || !state->owned || state->instance != xddx_current || xddx_current->fault) return;
    for (int o = 0; o < state->numOutputs; o++) {
        xf86OutputPtr output = state->outputs[o]->devPrivate;
        state->outputs[o]->crtc = output->crtc ? output->crtc->randr_crtc : NULL;
    }
}

static void destroy_records(struct xddx_randr *state)
{
    for (int o = 0; o < state->numOutputs; o++) {
        RROutputPtr output = state->outputs[o];
        if (!output) continue;
        xf86OutputPtr native = output->devPrivate;
        if (native && native->randr_output == output) native->randr_output = NULL;
        RRDeleteAllOutputProperties(output);
        xfree(output);
    }
    for (int c = 0; c < state->numCrtcs; c++) {
        RRCrtcPtr crtc = state->crtcs[c];
        if (!crtc) continue;
        xf86CrtcPtr native = crtc->devPrivate;
        if (native && native->randr_crtc == crtc) native->randr_crtc = NULL;
        xfree(crtc->gammaRed); xfree(crtc);
    }
    xfree(state->outputs); xfree(state->crtcs);
}
void xddx_randr_detach(ScreenPtr screen)
{
    struct xddx_randr *state = screen ? screen->randr_private : NULL;
    if (!state) return;
    if (!state->owned) { screen->randr_private = NULL; return; }
    if (state->instance != xddx_current) return;
    struct xddx_randr **link = &xddx_current->randr_screens;
    while (*link && *link != state) link = &(*link)->next;
    if (*link) *link = state->next;
    screen->randr_private = NULL;
    if (screen->CloseScreen == native_close) screen->CloseScreen = state->close;
    if (screen->CreateScreenResources == native_resources) screen->CreateScreenResources = state->create_resources;
    destroy_records(state);
    xfree(state);
}
void xddx_randr_release(unsigned long owner)
{
    struct xddx_randr *state = xddx_current ? xddx_current->randr_screens : NULL;
    while (state) {
        struct xddx_randr *next = state->next;
        if (owner == ~0ul || state->owner == owner) xddx_randr_detach(state->screen);
        state = next;
    }
}
static Bool native_close(int index, ScreenPtr screen)
{
    struct xddx_randr *state = screen ? screen->randr_private : NULL;
    if (!state || !state->owned || state->instance != xddx_current) return FALSE;
    CloseScreenProcPtr close = state->close;
    /* xf86CrtcCloseScreen (xf86Crtc.c 1.7.7 :745): the rotation shadows and
     * their damage go first (rotate.c, design 21.32). */
    xf86RotateCloseScreen(screen);
    xddx_cursors_detach(state->scrn);
    xddx_randr_detach(screen);
    return close ? close(index, screen) : FALSE;
}
static Bool native_resources(ScreenPtr screen)
{
    struct xddx_randr *state = screen ? screen->randr_private : NULL;
    if (!state || !state->owned || state->instance != xddx_current || xddx_current->fault) return FALSE;
    if (state->resources_ready) return TRUE;
    /* The previous hook may wrap itself, as RadeonCreateScreenResources does.
     * Temporarily unwrap so that it cannot recurse back into this hook. */
    screen->CreateScreenResources = state->create_resources;
    Bool ok = screen->CreateScreenResources && screen->CreateScreenResources(screen);
    state->create_resources = screen->CreateScreenResources;
    screen->CreateScreenResources = native_resources;
    if (!ok || xddx_current->fault) goto failed;
    for (int o = 0; o < state->numOutputs; o++) {
        xf86OutputPtr output = state->outputs[o]->devPrivate;
        unsigned long failures = xddx_current->alloc_failures;
        if (output->funcs->create_resources) output->funcs->create_resources(output);
        if (xddx_current->fault || failures != xddx_current->alloc_failures) goto failed;
        /* Pinned SetEDID publishes the EDID property on an existing output;
         * same-pointer ownership is explicitly supported by the shared view. */
        xf86OutputSetEDID(output, output->MonInfo);
        if (xddx_current->fault || failures != xddx_current->alloc_failures) goto failed;
        if (!RRPostPendingProperties(state->outputs[o]) || xddx_current->fault ||
            failures != xddx_current->alloc_failures) goto failed;
        if (output->crtc) state->outputs[o]->crtc = output->crtc->randr_crtc;
    }
    state->resources_ready = TRUE;
    return TRUE;
failed:
    xddx_randr_detach(screen);
    return FALSE;
}
int xf86CrtcScreenInit(ScreenPtr screen)
{
    if (!xddx_current || xddx_current->fault || !screen || screen->randr_private ||
        screen->myNum < 0 || screen->myNum >= MAXSCREENS ||
        !screen->CloseScreen || !screen->CreateScreenResources) return FALSE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!scrn || scrn->pScreen != screen || !scrn->privates ||
        xf86CrtcConfigPrivateIndex < 0 || xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES) return FALSE;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!cfg || cfg->num_crtc < 1 || cfg->num_crtc > 32 || !cfg->crtc ||
        cfg->num_output < 1 || cfg->num_output > 32 || !cfg->output ||
        cfg->compat_output < 0 || cfg->compat_output >= cfg->num_output) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++)
        if (!cfg->crtc[c] || cfg->crtc[c]->scrn != scrn || cfg->crtc[c]->randr_crtc ||
            cfg->crtc[c]->gamma_size <= 0 || cfg->crtc[c]->gamma_size > 65536 ||
            !cfg->crtc[c]->gamma_red || !cfg->crtc[c]->gamma_green || !cfg->crtc[c]->gamma_blue) return FALSE;
    for (int o = 0; o < cfg->num_output; o++) {
        if (!cfg->output[o] || cfg->output[o]->scrn != scrn || !cfg->output[o]->funcs ||
            cfg->output[o]->randr_output) return FALSE;
        if (cfg->output[o]->crtc) {
            int c = 0;
            while (c < cfg->num_crtc && cfg->crtc[c] != cfg->output[o]->crtc) c++;
            if (c == cfg->num_crtc) return FALSE;
        }
    }
    struct xddx_randr *state = xcalloc(1, sizeof(*state));
    if (!state) return FALSE;
    state->crtcs = xcalloc(cfg->num_crtc, sizeof(*state->crtcs));
    state->outputs = xcalloc(cfg->num_output, sizeof(*state->outputs));
    if (!state->crtcs || !state->outputs) goto failed;
    state->numCrtcs = cfg->num_crtc; state->numOutputs = cfg->num_output;
    for (int c = 0; c < state->numCrtcs; c++) {
        xf86CrtcPtr native = cfg->crtc[c];
        RRCrtcPtr crtc = state->crtcs[c] = xcalloc(1, sizeof(*crtc));
        if (!crtc) goto failed;
        crtc->devPrivate = native; crtc->pScreen = screen; crtc->gammaSize = native->gamma_size;
        crtc->gammaRed = xalloc(3 * crtc->gammaSize * sizeof(CARD16));
        if (!crtc->gammaRed) goto failed;
        crtc->gammaGreen = crtc->gammaRed + crtc->gammaSize;
        crtc->gammaBlue = crtc->gammaGreen + crtc->gammaSize;
        memcpy(crtc->gammaRed, native->gamma_red, crtc->gammaSize * sizeof(CARD16));
        memcpy(crtc->gammaGreen, native->gamma_green, crtc->gammaSize * sizeof(CARD16));
        memcpy(crtc->gammaBlue, native->gamma_blue, crtc->gammaSize * sizeof(CARD16));
    }
    for (int o = 0; o < state->numOutputs; o++) {
        RROutputPtr output = state->outputs[o] = xcalloc(1, sizeof(*output));
        if (!output) goto failed;
        output->devPrivate = cfg->output[o]; output->pScreen = screen;
    }
    /* Publication starts only after all allocations succeed. init clears its
     * input record, so initialize a temporary registry and copy its callback. */
    struct xddx_randr initial;
    if (!xddx_randr_init(screen, &initial)) goto failed;
    screen->randr_private = state;
    state->rrCrtcSetGamma = initial.rrCrtcSetGamma;
    state->screen = screen; state->scrn = scrn; state->instance = xddx_current;
    state->owned = TRUE; state->owner = xddx_current->alloc_owner;
    state->close = screen->CloseScreen; state->create_resources = screen->CreateScreenResources;
    state->next = xddx_current->randr_screens; xddx_current->randr_screens = state;
    for (int c = 0; c < state->numCrtcs; c++) cfg->crtc[c]->randr_crtc = state->crtcs[c];
    for (int o = 0; o < state->numOutputs; o++) cfg->output[o]->randr_output = state->outputs[o];
    screen->CloseScreen = native_close; screen->CreateScreenResources = native_resources;
    return TRUE; /* Native binding; no X protocol/rotation advertisement. */
failed:
    destroy_records(state); xfree(state); return FALSE;
}
