/* Initial native output discovery using whole pinned X server algorithms.
 * No scanout activation or hardware rollback is performed here.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86Modes.h"
#include "xf86DDC.h"
#include "xddx_edid.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

#define sscanf xddx_sscanf
#define NATIVE_CRTCS 2
#define NATIVE_OUTPUTS 8
#define NATIVE_MODES 512
#define POSITION_UNSET (-100000)
static char *direction[4] = {"normal", "left", "inverted", "right"};
#define DEFAULT_DPI 96 /* pinned xf86Priv.h */
static Bool xddx_discovery_ok(void)
{
    return xddx_current && xddx_current->discovery_dispatch && !xddx_current->fault &&
        xddx_current->alloc_failures == xddx_current->discovery_failures;
}
static void discard_modes(DisplayModePtr *head)
{
    DisplayModePtr mode = *head, chain = NULL;
    *head = NULL;
    unsigned count = 0;
    /* Collect before freeing, so even a malformed cycle/prev link cannot
     * revisit freed storage. No allocation is needed on the OOM path. */
    while (mode && count++ < 1024) {
        DisplayModePtr seen = chain;
        while (seen && seen != mode) seen = seen->next;
        if (seen) { mode = NULL; break; }
        DisplayModePtr next = mode->next;
        mode->next = chain; chain = mode; mode = next;
    }
    if (mode && !xddx_current->fault) xddx_current->fault = "discovery_mode_list_limit";
    /* A callback exceeding this hard bound leaves the remainder in the
     * instance's allocation tracker for failed-owner teardown. */
    while (chain) {
        DisplayModePtr next = chain->next;
        xfree(chain->name); xfree(chain); chain = next;
    }
}
/* Output callbacks return owned lists. Break short accidental cycles before
 * cleanup, then bound validation. Actual driver-generated lists are acyclic. */
static Bool xddx_discovery_modes(DisplayModePtr modes)
{
    DisplayModePtr slow = modes, fast = modes;
    for (int n = 0; fast && fast->next && n < NATIVE_MODES; n++) {
        slow = slow->next; fast = fast->next->next;
        if (slow == fast) {
            slow = modes;
            while (slow != fast) { slow = slow->next; fast = fast->next; }
            while (fast->next != slow) fast = fast->next;
            fast->next = NULL;
            if (!xddx_current->fault) xddx_current->fault = "discovery_mode_cycle";
            return FALSE;
        }
    }
    int n = 0;
    DisplayModePtr previous = NULL;
    for (DisplayModePtr m = modes; m; m = m->next) {
        if (++n > NATIVE_MODES || m->prev != previous || !m->name ||
            m->Clock <= 0 || m->Clock > 1000000 || m->HDisplay <= 0 || m->VDisplay <= 0 ||
            m->HDisplay > m->HSyncStart || m->HSyncStart >= m->HSyncEnd || m->HSyncEnd >= m->HTotal ||
            m->VDisplay > m->VSyncStart || m->VSyncStart >= m->VSyncEnd || m->VSyncEnd >= m->VTotal ||
            m->HTotal > 16384 || m->VTotal > 16384 || m->VScan < 0 || m->VScan > 16) {
            if (!xddx_current->fault) xddx_current->fault = "discovery_bad_modes";
            return FALSE;
        }
        previous = m;
    }
    return xddx_discovery_ok();
}
static xf86OutputStatus discovery_detect(xf86OutputPtr output)
{
    unsigned long owner = xddx_current->alloc_owner;
    xf86OutputStatus result = output->funcs->detect(output);
    xddx_current->alloc_owner = owner;
    if (result < XF86OutputStatusConnected || result > XF86OutputStatusUnknown) {
        if (!xddx_current->fault) xddx_current->fault = "discovery_bad_status";
    }
    return result;
}
static DisplayModePtr discovery_get_modes(xf86OutputPtr output)
{
    unsigned long owner = xddx_current->alloc_owner;
    DisplayModePtr result = output->funcs->get_modes(output);
    xddx_current->alloc_owner = owner;
    if (output->mm_width < 0 || output->mm_height < 0 || output->mm_width > 65535 || output->mm_height > 65535) {
        if (!xddx_current->fault) xddx_current->fault = "discovery_bad_dimensions";
    }
    return result;
}
static int discovery_mode_valid(xf86OutputPtr output, DisplayModePtr mode)
{
    unsigned long owner = xddx_current->alloc_owner;
    int result = output->funcs->mode_valid(output, mode);
    xddx_current->alloc_owner = owner;
    return result;
}
/* xorg.conf is not a native endpoint. Reject its request explicitly. */
DisplayModePtr xf86GetMonitorModes(ScrnInfoPtr scrn, XF86ConfMonitorPtr monitor)
{
    (void)scrn;
    if (monitor && xddx_current && !xddx_current->fault)
        xddx_current->fault = "discovery_config_monitor_unsupported";
    return NULL;
}
struct default_mode { const char *name; int clock, h[4], v[4], flags; };
static const struct default_mode defaults[] = {
#include "defmodes.inc"
};
/* The pinned xf86GetDefaultModes duplicates xf86DefaultModes. Reuse the
 * shared deterministic representation of that same generated mode table. */
DisplayModePtr xf86GetDefaultModes(void)
{
    DisplayModePtr head = NULL;
    for (unsigned i = 0; i < sizeof(defaults) / sizeof(*defaults); i++) {
        const struct default_mode *d = &defaults[i];
        DisplayModeRec value = {.name = (char *)d->name, .type = M_T_DEFAULT, .Clock = d->clock,
            .HDisplay = d->h[0], .HSyncStart = d->h[1], .HSyncEnd = d->h[2], .HTotal = d->h[3],
            .VDisplay = d->v[0], .VSyncStart = d->v[1], .VSyncEnd = d->v[2], .VTotal = d->v[3],
            .Flags = d->flags};
        DisplayModePtr m = xf86DuplicateMode(&value);
        if (!m) { discard_modes(&head); return NULL; }
        head = xf86ModesAdd(head, m);
    }
    return head;
}
#define malloc xddx_malloc
#define free xddx_free
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#include "gen/xf86Initial.c.inc"
#pragma clang diagnostic pop
#undef malloc
#undef free

/* Heap snapshots avoid placing the large pinned records on the kernel stack.
 * EDID/status/driver-private mutations belong to detection and are not rolled
 * back: a callback may already have freed its old EDID or touched I2C. */
struct discovery_save {
    xf86CrtcConfigRec config;
    ScrnInfoRec scrn;
    DispRec display;
    xf86CrtcRec crtcs[NATIVE_CRTCS];
    CARD16 gamma[NATIVE_CRTCS][3 * 256];
    xf86OutputRec outputs[NATIVE_OUTPUTS];
};
static Bool native_config(ScrnInfoPtr scrn)
{
    if (!xddx_current || xddx_current->fault || !scrn || !scrn->display ||
        !scrn->privates || xf86CrtcConfigPrivateIndex < 0 ||
        xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES) return FALSE;
    struct xddx_screen *native = xddx_screen(scrn);
    if (!native || !native->used || native->scrn != scrn || native->dga) return FALSE;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!cfg || cfg->num_crtc < 1 || cfg->num_crtc > NATIVE_CRTCS || !cfg->crtc ||
        cfg->num_output < 1 || cfg->num_output > NATIVE_OUTPUTS || !cfg->output ||
        cfg->minWidth < 1 || cfg->minHeight < 1 || cfg->maxWidth < cfg->minWidth ||
        cfg->maxHeight < cfg->minHeight || cfg->maxWidth > 8192 || cfg->maxHeight > 8192 ||
        scrn->display->virtualX < 0 || scrn->display->virtualY < 0 ||
        scrn->display->virtualX > cfg->maxWidth || scrn->display->virtualY > cfg->maxHeight ||
        ((scrn->display->virtualX == 0) != (scrn->display->virtualY == 0)) ||
        (scrn->pScreen && scrn->pScreen->randr_private)) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++) {
        xf86CrtcPtr crtc = cfg->crtc[c];
        if (!crtc || crtc->scrn != scrn || !crtc->funcs || crtc->active ||
            crtc->rotation != RR_Rotate_0 || crtc->transformPresent || crtc->transform_in_use ||
            crtc->rotatedPixmap || crtc->rotatedData || crtc->gamma_size != 256 ||
            !crtc->gamma_red || !crtc->gamma_green || !crtc->gamma_blue) return FALSE;
    }
    for (int o = 0; o < cfg->num_output; o++) {
        xf86OutputPtr output = cfg->output[o];
        if (!output || output->scrn != scrn || !output->name || !output->options || output->conf_monitor ||
            !output->funcs || !output->funcs->detect || !output->funcs->get_modes || !output->funcs->mode_valid)
            return FALSE;
        const char *rotation = xf86GetOptValString(output->options, OPTION_ROTATE);
        if ((rotation && xf86NameCmp(rotation, "normal")) ||
            xf86GetOptValString(output->options, OPTION_PANNING)) return FALSE;
        double frequency;
        if (xf86GetOptValFreq(output->options, OPTION_MIN_CLOCK, OPTUNITS_KHZ, &frequency) &&
            !(frequency >= 0 && frequency <= 1000000)) return FALSE;
        if (xf86GetOptValFreq(output->options, OPTION_MAX_CLOCK, OPTUNITS_KHZ, &frequency) &&
            !(frequency >= 0 && frequency <= 1000000)) return FALSE;
        const char *position = xf86GetOptValString(output->options, OPTION_POSITION);
        int x, y;
        if (position && (sscanf(position, "%d %d", &x, &y) != 2 ||
            x < -32768 || x > 32767 || y < -32768 || y > 32767)) return FALSE;
        if (output->mm_width < 0 || output->mm_height < 0 ||
            output->mm_width > 65535 || output->mm_height > 65535) return FALSE;
    }
    return TRUE;
}
static struct discovery_save *discovery_begin(ScrnInfoPtr scrn, Bool initial)
{
    if (!xddx_current) return NULL;
    if (xddx_current->discovery_dispatch) {
        if (!xddx_current->fault) xddx_current->fault = "discovery_reentrant";
        return NULL;
    }
    if (!native_config(scrn)) return NULL;
    if (!initial) {
        xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
        if (scrn->modes || scrn->currentMode) return NULL;
        for (int c = 0; c < cfg->num_crtc; c++)
            if (cfg->crtc[c]->enabled || cfg->crtc[c]->desiredMode.name) return NULL;
    }
    struct discovery_save *save = xalloc(sizeof(*save));
    if (!save) return NULL;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    save->config = *cfg; save->scrn = *scrn; save->display = *scrn->display;
    for (int c = 0; c < cfg->num_crtc; c++) {
        save->crtcs[c] = *cfg->crtc[c];
        memcpy(save->gamma[c], cfg->crtc[c]->gamma_red, 256 * sizeof(CARD16));
        memcpy(save->gamma[c] + 256, cfg->crtc[c]->gamma_green, 256 * sizeof(CARD16));
        memcpy(save->gamma[c] + 512, cfg->crtc[c]->gamma_blue, 256 * sizeof(CARD16));
    }
    for (int o = 0; o < cfg->num_output; o++) {
        save->outputs[o] = *cfg->output[o];
        cfg->output[o]->probed_modes = NULL;
    }
    if (initial) { cfg->options = NULL; scrn->modes = NULL; scrn->currentMode = NULL; }
    xddx_current->discovery_failures = xddx_current->alloc_failures;
    xddx_current->discovery_dispatch = TRUE;
    return save;
}
static Bool discovery_finish(ScrnInfoPtr scrn, struct discovery_save *save, Bool initial, Bool ok)
{
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    ok = ok && xddx_discovery_ok();
    if (initial && ok) {
        /* Refuse plans where routing/position leaves the allocated desktop. */
        int active = 0;
        for (int c = 0; c < cfg->num_crtc; c++) {
            xf86CrtcPtr crtc = cfg->crtc[c];
            if (!crtc->enabled) continue;
            active++;
            if (crtc->desiredX < 0 || crtc->desiredY < 0 ||
                crtc->desiredX > scrn->virtualX || crtc->desiredY > scrn->virtualY ||
                crtc->desiredMode.HDisplay > scrn->virtualX - crtc->desiredX ||
                crtc->desiredMode.VDisplay > scrn->virtualY - crtc->desiredY) ok = FALSE;
        }
        ok = ok && active && scrn->modes && scrn->currentMode;
    }
    for (int o = 0; o < cfg->num_output; o++) {
        xf86OutputPtr output = cfg->output[o];
        if (ok) discard_modes(&save->outputs[o].probed_modes);
        else {
            discard_modes(&output->probed_modes);
            output->probed_modes = save->outputs[o].probed_modes;
            output->crtc = save->outputs[o].crtc;
            output->initial_x = save->outputs[o].initial_x;
            output->initial_y = save->outputs[o].initial_y;
            output->initial_rotation = save->outputs[o].initial_rotation;
            output->initialTotalArea = save->outputs[o].initialTotalArea;
            output->initialTrackingArea = save->outputs[o].initialTrackingArea;
            memcpy(output->initialBorder, save->outputs[o].initialBorder, sizeof(output->initialBorder));
        }
    }
    if (initial) {
        if (ok) { discard_modes(&save->scrn.modes); xfree(save->config.options); }
        else {
            discard_modes(&scrn->modes); xfree(cfg->options); *cfg = save->config;
            *scrn->display = save->display;
            scrn->modes = save->scrn.modes; scrn->currentMode = save->scrn.currentMode;
            scrn->virtualX = save->scrn.virtualX; scrn->virtualY = save->scrn.virtualY;
            for (int c = 0; c < cfg->num_crtc; c++) {
                *cfg->crtc[c] = save->crtcs[c];
                memcpy(cfg->crtc[c]->gamma_red, save->gamma[c], 256 * sizeof(CARD16));
                memcpy(cfg->crtc[c]->gamma_green, save->gamma[c] + 256, 256 * sizeof(CARD16));
                memcpy(cfg->crtc[c]->gamma_blue, save->gamma[c] + 512, 256 * sizeof(CARD16));
            }
        }
    }
    xddx_current->discovery_dispatch = FALSE;
    xfree(save);
    return ok;
}
Bool xf86InitialConfiguration(ScrnInfoPtr scrn, Bool canGrow)
{
    struct discovery_save *save = discovery_begin(scrn, TRUE);
    if (!save) return FALSE;
    unsigned long owner = xddx_current->alloc_owner;
    Bool ok = xddx_initial_configuration_core(scrn, canGrow);
    xddx_current->alloc_owner = owner;
    return discovery_finish(scrn, save, TRUE, ok);
}
void xf86ProbeOutputModes(ScrnInfoPtr scrn, int maxX, int maxY)
{
    if (maxX < 0 || maxY < 0 || maxX > 8192 || maxY > 8192) return;
    struct discovery_save *save = discovery_begin(scrn, FALSE);
    if (!save) return;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_probe_output_modes_core(scrn, maxX, maxY);
    xddx_current->alloc_owner = owner;
    (void)discovery_finish(scrn, save, FALSE, TRUE);
}
