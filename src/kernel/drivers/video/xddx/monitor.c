/* Native monitor timings: complete X server 1.7.7 EDID/CVT/GTF algorithms.
 * SPDX-License-Identifier: MIT
 * Platform adaptation: recoverable allocation and screen-owned mode lists.
 * See third_party/xorg-server-headers/PATCHES.md for every generated change. */
#include "xf86.h"
#define _PARSE_EDID_
#include "gen/edid.h.inc"
#include "xddx.h"
#include "randrstr.h" /* RR_Rotate_* for xf86ModeWidth/Height (E1) */
#include "xf86DDC.h"
#include "xf86Parser.h"
#include "xorgVersion.h"
#include <string.h>
#include <stdio.h>

/* Single-threaded server request, never exposed outside this combined port. */
static bool allocation_failed;
/* Native configuration has no text-file Modes sections. Explicit parsed
 * monitor records may still carry resolved UseModes links. */
static XF86ConfigRec native_config;
static XF86ConfigPtr xf86configptr = &native_config;
#include "gen/Monitor.c.inc"
void xddx_modes_begin(void) { allocation_failed = false; }
Bool xddx_modes_failed(void) { return allocation_failed; }
static void *mode_alloc(unsigned long size, Bool zero)
{
    void *p = xddx_alloc(size, zero);
    if (!p) allocation_failed = true;
    return p;
}
static char *mode_strdup(const char *name)
{
    unsigned long size = strlen(name) + 1;
    char *copy = mode_alloc(size, FALSE);
    if (copy) memcpy(copy, name, size);
    return copy;
}
void xf86SetModeDefaultName(DisplayModePtr mode)
{
    char name[32];
    /* xf86Modes.c 1.7.7: "%dx%d%s", with "i" for an interlaced mode. */
    snprintf(name, sizeof(name), "%dx%d%s", mode->HDisplay, mode->VDisplay,
             (mode->Flags & V_INTERLACE) ? "i" : "");
    char *copy = mode_strdup(name);
    if (!copy) return;
    xfree(mode->name);
    mode->name = copy;
}
/* Logging needs no transient heap allocations; the platform consumes double
 * arguments without invoking the kernel's integer printf on them. */
void xf86PrintModeline(int index, DisplayModePtr mode)
{
    xf86DrvMsg(index, X_INFO, "Modeline %s %d %d %d %d %d %d %d %d %d flags 0x%x\n",
        mode->name, mode->Clock, mode->HDisplay, mode->HSyncStart, mode->HSyncEnd,
        mode->HTotal, mode->VDisplay, mode->VSyncStart, mode->VSyncEnd, mode->VTotal, mode->Flags);
}
Bool xf86ModeIsReduced(const DisplayModeRec *mode);
DisplayModePtr xf86PruneDuplicateModes(DisplayModePtr modes);
DisplayModePtr xf86GTFMode(int h, int v, float hz, int interlaced, int margins);
/* rint is xddx_dix.h's xddx_rint, newlib's fdlibm s_rint.c (xddx/math/rint.c,
 * the one libm of every port since fx-xddxinteg round 2), and fabs the exact
 * builtin. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
/* Pinned CVT/GTF retain intermediate spreadsheet results for documentation. */
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
/* fx-ddxchrome (E7): bound CVT/GTF's integer products and reject nonfinite or
 * negative refresh rates without trusting comparisons on a signaling NaN. */
static Bool xddx_cvt_valid(int w, int h, float rate)
{
    union { float f; uint32_t u; } r = { rate };
    return w >= 8 && w <= 8192 && h >= 2 && h <= 8192 &&
           !(r.u & 0x80000000u) && r.u < 0x7f800000u &&
           (rate == 0 || (rate >= 1 && rate <= 240));
}
void xddx_decode_standard_timings(Uchar *, struct std_timings *, struct edid_version *, int); /* ddc.c, E9 */
#define bits_to_bytes(bits) (((bits) + 7) >> 3)
#include "gen/mode_helpers.c.inc"
#undef bits_to_bytes
#include "gen/xf86cvt.c.inc"
#include "gen/xf86gtf.c.inc"
#include "gen/xf86EdidModes.c.inc"
#pragma GCC diagnostic pop

void xddx_edid_modes_free(DisplayModePtr modes)
{
    while (modes) xf86DeleteMode(&modes, modes);
}

/* Prepare only new modes. Existing lists may include one contiguous default
 * pool, which must never be individually deleted by the EDID deduplicator. */
Bool xddx_edid_monitor_prepare(int index, MonPtr staged, xf86MonPtr ddc)
{
    if (!xddx_current || !xddx_ddc_enabled() || !staged || !ddc ||
        index < 0 || (unsigned)index >= XDDX_MAX_SCREENS || !xf86Screens[index] ||
        staged->nHsync < 0 || staged->nHsync > MAX_HSYNC ||
        staged->nVrefresh < 0 || staged->nVrefresh > MAX_VREFRESH) return FALSE;
    staged->Modes = staged->Last = NULL;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = (unsigned long)index + 1;
    allocation_failed = false;
    edid_monitor_set(index, staged, ddc);
    xddx_current->alloc_owner = owner;
    if (allocation_failed) {
        xddx_edid_modes_free(staged->Modes);
        staged->Modes = staged->Last = NULL;
        return FALSE;
    }
    return TRUE;
}

Bool xddx_edid_monitor_valid(MonPtr monitor)
{
    if (!monitor) return FALSE;
    DisplayModePtr m = monitor->Modes, last = NULL;
    unsigned count = 0;
    while (m && ++count <= 4096) { last = m; m = m->next; }
    return !m && last == monitor->Last;
}

void xddx_edid_monitor_commit(MonPtr target, MonPtr staged)
{
    DisplayModePtr previous = target->Modes, last = target->Last;
    if (previous) {
        if (staged->Modes) {
            last->next = staged->Modes;
            staged->Modes->prev = last;
        } else staged->Last = last;
        staged->Modes = previous;
    }
    *target = *staged;
}

void xf86EdidMonitorSet(int index, MonPtr monitor, xf86MonPtr ddc)
{
    if (!xddx_edid_monitor_valid(monitor)) return;
    MonRec staged = *monitor;
    if (xddx_edid_monitor_prepare(index, &staged, ddc))
        xddx_edid_monitor_commit(monitor, &staged);
}

/* fx-ddxcirrus (shared since fx-xddxinteg): the RandR-style check of one mode
 * against an EDID monitor's sync ranges (the pinned xf86ValidateModesSync, 1%
 * tolerance) and maximum pixel clock. xf86ValidateModes itself uses
 * xf86CheckModeForMonitor, as 1.7.7 does. */
Bool xddx_monitor_mode_allowed(ScrnInfoPtr scrn, DisplayModePtr mode);
Bool xddx_monitor_mode_allowed(ScrnInfoPtr scrn, DisplayModePtr mode)
{
    MonPtr mon=scrn->monitor;
    if(!mon || !mon->DDC)return TRUE;
    DisplayModePtr next=mode->next;
    mode->next=NULL;
    xf86ValidateModesSync(scrn,mode,mon);
    mode->next=next;
    return mode->status==MODE_OK && (!mon->maxPixClock || mode->Clock<=mon->maxPixClock);
}
