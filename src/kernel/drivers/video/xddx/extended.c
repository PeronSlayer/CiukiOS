/* Shared optional server services, from the single pinned server archive.
 * SPDX-License-Identifier: MIT
 * No hardware programming lives here: the DDX supplies I2C bit callbacks.
 * See third_party/xorg-server-headers/PATCHES.md for every adaptation. */
#define _PARSE_EDID_
#include "xddx.h"
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "xddx_edid.h"
#include "xf86Modes.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include "X11/Xatom.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
/* The pinned CRTC records use the same matrix representations as pixman.
 * No transform/rotation endpoint is claimed by these identity initializers. */
static void pixman_transform_init_identity(PictTransform *t)
{
    memset(t, 0, sizeof(*t));
    for (int i = 0; i < 3; i++) t->matrix[i][i] = 65536;
}
static void pixman_f_transform_init_identity(struct pict_f_transform *t)
{
    memset(t, 0, sizeof(*t));
    for (int i = 0; i < 3; i++) t->m[i][i] = 1;
}
static Bool pixman_transform_is_identity(const PictTransform *t)
{
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
            if (t->matrix[y][x] != (x == y ? 65536 : 0)) return FALSE;
    return TRUE;
}
#include "gen/rrtransform.c.inc"
int xf86CrtcConfigPrivateIndex = -1;
#define EDID_ATOM_NAME "EDID" /* pinned xf86Crtc.c */
/* Native screens have no xorg.conf Monitor sections. Retain the pinned
 * schema; no parser or per-output config result is fabricated. */
static Bool xddx_output_options(xf86OutputPtr);
static Bool xddx_rr_set_property(ScreenPtr screen, RROutputPtr output, Atom atom, RRPropertyValuePtr value)
{
    xf86OutputPtr native = output->devPrivate;
    (void)screen;
    return native && (!native->funcs->set_property || native->funcs->set_property(native, atom, value));
}
static void xddx_rr_get_property(ScreenPtr screen, RROutputPtr output, Atom atom)
{
    xf86OutputPtr native = output->devPrivate;
    (void)screen;
    if (native && native->funcs->get_property) native->funcs->get_property(native, atom);
}
#include "gen/rrproperty.c.inc"
#define rrScrPriv(screen) struct xddx_randr *pScrPriv = (screen) ? (screen)->randr_private : NULL
#include "gen/randr.c.inc"
#include "gen/rrcrtc.c.inc"
#include "gen/xf86RandR12.c.inc"
#undef rrScrPriv
Bool xddx_randr_init(ScreenPtr screen, struct xddx_randr *state)
{
    if (!screen || !state || screen->randr_private) return FALSE;
    memset(state, 0, sizeof(*state));
    state->rrCrtcSetGamma = xf86RandR12CrtcSetGamma;
    screen->randr_private = state;
    return TRUE;
}
/* Selected whole pinned definitions; malloc/free use the server tracker. */
#define malloc xddx_malloc
#define free xddx_free
static Bool xddx_crtc_identity(xf86CrtcPtr crtc)
{
    return crtc->rotation == RR_Rotate_0 && !crtc->transformPresent &&
        !crtc->transform_in_use && !crtc->rotatedPixmap && !crtc->rotatedData;
}
static void xddx_mode_notify(ScrnInfoPtr scrn)
{
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!xddx_current->fault) xddx_randr_notify(scrn);
    if (!xddx_current->fault && cfg->xf86_crtc_notify) cfg->xf86_crtc_notify(scrn->pScreen);
}
#include "gen/xf86Crtc.c.inc"

/* Private native preflight, separate from pinned dispatch. Reject incomplete
 * callback tables before any hardware access. The lock hook's Boolean means
 * "unlock needed", not "lock successful" (pinned xf86Crtc.h). */
static xf86CrtcConfigPtr xddx_mode_config(ScrnInfoPtr scrn)
{
    if (!xddx_current || xddx_current->fault || !scrn || !scrn->vtSema ||
        !scrn->privates || xf86CrtcConfigPrivateIndex < 0 ||
        xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES) return NULL;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!cfg || cfg->num_crtc < 1 || cfg->num_crtc > 32 || !cfg->crtc ||
        cfg->num_output < 0 || cfg->num_output > 32 || (cfg->num_output && !cfg->output)) return NULL;
    for (int c = 0; c < cfg->num_crtc; c++) {
        xf86CrtcPtr crtc = cfg->crtc[c];
        if (!crtc || crtc->scrn != scrn || !crtc->funcs || !crtc->funcs->dpms ||
            !xddx_crtc_identity(crtc)) return NULL;
        const xf86CrtcFuncsRec *f = crtc->funcs;
        if (!f->set_mode_major && (!f->lock || !f->unlock || !f->mode_fixup ||
            !f->prepare || !f->mode_set || !f->gamma_set || !f->commit)) return NULL;
    }
    for (int o = 0; o < cfg->num_output; o++) {
        xf86OutputPtr output = cfg->output[o];
        if (!output || output->scrn != scrn || !output->funcs || !output->funcs->dpms) return NULL;
        if (output->crtc) {
            int c = 0;
            while (c < cfg->num_crtc && cfg->crtc[c] != output->crtc) c++;
            if (c == cfg->num_crtc) return NULL;
            const xf86OutputFuncsRec *f = output->funcs;
            if (!output->crtc->funcs->set_mode_major &&
                (!f->mode_fixup || !f->prepare || !f->mode_set || !f->commit)) return NULL;
        }
    }
    return cfg;
}
void xf86DisableUnusedFunctions(ScrnInfoPtr scrn)
{
    if (xddx_mode_config(scrn)) xddx_disable_unused_core(scrn);
}
Bool xf86CrtcSetModeTransform(xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation,
                             RRTransformPtr transform, int x, int y)
{
    if (!crtc || !mode || transform || rotation != RR_Rotate_0) return FALSE;
    xf86CrtcConfigPtr cfg = xddx_mode_config(crtc->scrn);
    if (!cfg) return FALSE;
    int c = 0;
    while (c < cfg->num_crtc && cfg->crtc[c] != crtc) c++;
    if (c == cfg->num_crtc || mode->HDisplay <= 0 || mode->VDisplay <= 0 ||
        x < 0 || y < 0 || x > crtc->scrn->virtualX || y > crtc->scrn->virtualY ||
        mode->HDisplay > crtc->scrn->virtualX - x ||
        mode->VDisplay > crtc->scrn->virtualY - y) return FALSE;
    DisplayModeRec previous = crtc->mode;
    int previous_x = crtc->x, previous_y = crtc->y;
    Rotation previous_rotation = crtc->rotation;
    Bool active = crtc->active, enabled = crtc->enabled;
    unsigned long effects = xddx_current->mode_effects;
    Bool ok = xddx_crtc_mode_core(crtc, mode, rotation, transform, x, y);
    if (!ok) {
        crtc->mode = previous; crtc->active = active; crtc->enabled = enabled;
        crtc->x = previous_x; crtc->y = previous_y; crtc->rotation = previous_rotation;
        if (effects != xddx_current->mode_effects && !xddx_current->fault)
            xddx_current->fault = "mode_commit_failed";
    }
    return ok;
}
struct xddx_mode_snapshot {
    xf86CrtcRec crtc;
    xf86CrtcPtr route;
};
static Bool xddx_modes_dispatch(ScrnInfoPtr scrn, DisplayModePtr mode, Rotation rotation, Bool single)
{
    xf86CrtcConfigPtr cfg = xddx_mode_config(scrn);
    if (!cfg || (single && (!mode || rotation != RR_Rotate_0))) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++)
        if (cfg->crtc[c]->desiredTransformPresent ||
            cfg->crtc[c]->desiredRotation != RR_Rotate_0 ||
            (!single && cfg->crtc[c]->enabled && !cfg->crtc[c]->desiredMode.CrtcHDisplay &&
             !scrn->currentMode)) return FALSE;
    int count = cfg->num_crtc > cfg->num_output ? cfg->num_crtc : cfg->num_output;
    struct xddx_mode_snapshot *save = xcalloc(count, sizeof(*save));
    if (!save) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++) save[c].crtc = *cfg->crtc[c];
    for (int o = 0; o < cfg->num_output; o++) save[o].route = cfg->output[o]->crtc;
    int compat = cfg->compat_output;
    /* The pinned inline assumes a valid compatibility index. A native screen
     * may have no outputs during teardown; refuse without touching hardware. */
    if (!cfg->num_output || compat < 0 || compat >= cfg->num_output) { xfree(save); return FALSE; }
    unsigned long effects = xddx_current->mode_effects;
    Bool ok = single ? xddx_single_mode_core(scrn, mode, rotation) : xddx_desired_modes_core(scrn);
    ok = ok && !xddx_current->fault;
    if (!ok) {
        for (int c = 0; c < cfg->num_crtc; c++) *cfg->crtc[c] = save[c].crtc;
        for (int o = 0; o < cfg->num_output; o++) cfg->output[o]->crtc = save[o].route;
        if (effects != xddx_current->mode_effects && !xddx_current->fault)
            xddx_current->fault = "mode_commit_failed";
    }
    xfree(save);
    return ok;
}
Bool xf86SetDesiredModes(ScrnInfoPtr scrn) { return xddx_modes_dispatch(scrn, NULL, RR_Rotate_0, FALSE); }
Bool xf86SetSingleMode(ScrnInfoPtr scrn, DisplayModePtr mode, Rotation rotation)
{ return xddx_modes_dispatch(scrn, mode, rotation, TRUE); }
static Bool xddx_output_options(xf86OutputPtr output)
{
    output->options = xalloc(sizeof(xf86OutputOptions));
    if (!output->options) return FALSE;
    memcpy(output->options, xf86OutputOptions, sizeof(xf86OutputOptions));
    return TRUE;
}
struct _OsTimerRec {
    OsTimerPtr next;
    CARD32 expires, delta;
    OsTimerCallback callback;
    pointer arg;
    unsigned long owner;
};
#define timers (xddx_current->timers)
#define GetTimeInMillis xddx_time
#include "gen/WaitFor.c.inc"
#undef GetTimeInMillis
#undef timers
void xddx_timer_check(void) { if (xddx_current) TimerCheck(); }
void xddx_timer_release(unsigned long owner)
{
    if (!xddx_current) return;
    OsTimerPtr *link = &xddx_current->timers;
    while (*link) {
        OsTimerPtr t = *link;
        if (!owner || t->owner == owner) { *link = t->next; t->next = NULL; }
        else link = &t->next;
    }
}
#undef malloc
#undef free
/* No Unix SIGIO source exists in the serialized kernel server. */
static int xf86BlockSIGIO(void) { return 0; }
static void xf86UnblockSIGIO(int old) { (void)old; }
#include "gen/xf86i2c.c.inc"
#include "gen/xf86cvt.c.inc"
/* include/misc.h: packed pixel size rounded to complete bytes. */
#define bits_to_bytes(bits) (((bits) + 7) >> 3)
#include "gen/xf86Mode.c.inc"
#include "gen/xf86Modes.c.inc"
#undef bits_to_bytes
#include "gen/interpret_edid.c.inc"
xf86MonPtr xddx_edid_copy(int index, const unsigned char *raw, unsigned bytes)
{
    if (!raw || bytes < 128 || bytes > 32768) return NULL;
    unsigned char *copy = xalloc(bytes);
    if (!copy) return NULL;
    memcpy(copy, raw, bytes);
    xf86MonPtr monitor = xf86InterpretEDID(index, copy);
    if (!monitor) xfree(copy);
    return monitor;
}
xf86MonPtr xddx_edid_clone(xf86MonPtr original)
{
    if (!original || !original->rawData) return NULL;
    unsigned bytes = 128;
    if (original->flags & EDID_COMPLETE_RAWDATA) {
        if (original->no_sections < 0 || original->no_sections > 255) return NULL;
        bytes *= 1 + (unsigned)original->no_sections;
    }
    xf86MonPtr monitor = xalloc(sizeof(*monitor));
    if (!monitor) return NULL;
    *monitor = *original;
    monitor->rawData = xalloc(bytes);
    if (!monitor->rawData) { xfree(monitor); return NULL; }
    memcpy(monitor->rawData, original->rawData, bytes);
    return monitor;
}
#include "gen/ddc.c.inc"
#include "gen/xf86gtf.c.inc"
#undef MARGIN_PERCENT
#undef CELL_GRAN
/* OOM is an atomic refusal of mode discovery, not a truncated EDID list.
 * Nested CVT/GTF/DMT/name allocations use the same instance counter. */
#include "gen/xf86EdidModes.c.inc"
DisplayModePtr xf86DDCGetModes(int index, xf86MonPtr monitor)
{
    if (!xddx_current || !monitor) return NULL;
    unsigned long before = xddx_current->alloc_failures;
    DisplayModePtr modes = xddx_ddc_get_modes_core(index, monitor);
    if (before != xddx_current->alloc_failures) {
        while (modes) xf86DeleteMode(&modes, modes);
        return NULL;
    }
    return modes;
}
Bool xf86SetDDCproperties(ScrnInfoPtr scrn, xf86MonPtr monitor)
{
    if (!scrn || !scrn->monitor) return FALSE;
    /* The output owns the EDID, the compatibility monitor borrows it. */
    scrn->monitor->DDC = monitor;
    if (monitor) xf86EdidMonitorSet(scrn->scrnIndex, scrn->monitor, monitor);
    return TRUE;
}
#include "fi1236.h"
#include "msp3430.h"
#include "tda9885.h"
#include "uda1380.h"
#define free xddx_free
/* The upstream modules call the same I2C API and platform delay. */
#define usleep xddx_usleep
#include "gen/fi1236.c.inc"
#include "gen/msp3430.c.inc"
#include "gen/tda9885.c.inc"
#include "gen/uda1380.c.inc"
#undef usleep
#undef malloc
#undef free
#pragma clang diagnostic pop

const char *const *xddx_server_modules(void)
{
    static const char *const names[] = {"ddc", "fi1236", "msp3430", "tda9885", "uda1380", NULL};
    return names;
}

/* The upstream bus list lives in the current server instance. Unregister
 * before its owning allocations are reclaimed, including failed PreInit.
 * Heap reclamation itself frees records and names; do not free them twice. */
void xddx_i2c_release(int screen)
{
    if (!xddx_current) return;
    I2CBusPtr *link = &xddx_current->i2c_buses;
    while (*link) {
        I2CBusPtr bus = *link;
        if (screen < 0 || bus->scrnIndex == screen) {
            *link = bus->NextBus;
            bus->NextBus = NULL;
        } else link = &bus->NextBus;
    }
}
