/* Native DDC readers and EDID interpretation from X server 1.7.7.
 * SPDX-License-Identifier: MIT
 * Native monitor policy and pending properties use the same opt-in. */
#include "xf86.h"
#define _PARSE_EDID_
#include "gen/edid.h.inc"
#include "xddx.h"
#include "xf86DDC.h"
#include <string.h>
#include <stdio.h>

__attribute__((weak)) bool xddx_driver_ddc(void)
{ bool (*h)(void) = XDDX_HOOK(driver_ddc); return h ? h() : false; }

/* The port opted into native DDC: I2C DDC2 (xddx_driver_ddc) or the
 * DDC-only VBE broker with its complete transport (fx-ddxintel). The
 * parser, monitor policy and properties serve both readers. */
bool xddx_ddc_enabled(void) { return xddx_driver_ddc() || xddx_vbe_ddc_available(); }
static bool xddx_ddc_screen_valid(int index)
{
    return xddx_ddc_enabled() && xddx_current && index >= 0 &&
        (unsigned)index < XDDX_MAX_SCREENS && xf86Screens[index];
}

static bool xddx_edid_base_valid(const unsigned char *raw)
{
    static const unsigned char header[8] = {0, 255, 255, 255, 255, 255, 255, 0};
    unsigned sum = 0;
    if (memcmp(raw, header, sizeof(header))) return false;
    for (unsigned i = 0; i < EDID1_LEN; i++) sum += raw[i];
    return !(sum & 255);
}

/* Integer soft-float code can implement this builtin without a libm call. */
#define fabs(x) __builtin_fabs(x)
#pragma GCC diagnostic push
/* Upstream TestDDC1 compares an int sample with its unsigned callback. */
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "gen/interpret_edid.c.inc"
#include "gen/print_edid.c.inc"
#include "gen/ddc.c.inc"
#pragma GCC diagnostic pop

/* E9 (fx-ddxintel, shared since fx-xddxinteg): decode `count` (at most eight)
 * standard timings from raw EDID bytes with the pinned base decoder above;
 * missing entries are the EDID "unused" code 0x0101 and decode to zero. */
void xddx_decode_standard_timings(Uchar *c, struct std_timings *t, struct edid_version *v, int count)
{
    Uchar raw[STD_TIMINGS * STD_TIMING_INFO_LEN];
    struct std_timings all[STD_TIMINGS];
    if (count < 0) count = 0;
    if (count > STD_TIMINGS) count = STD_TIMINGS;
    memset(raw, 1, sizeof(raw));
    memcpy(raw, c, (size_t)count * STD_TIMING_INFO_LEN);
    get_std_timing_section(raw, all, v);
    memcpy(t, all, (size_t)count * sizeof(*t));
}

/* The pinned property module stages its writes until both policy and storage
 * can commit. There is no X client/root-window protocol in this kernel. */
struct ddc_property_stage {
    MonRec monitor;
    struct xddx_property_update updates[2];
    unsigned count;
    bool failed;
};
static struct ddc_property_stage *property_stage;
static void stage_monitor(int index, MonPtr unused, xf86MonPtr ddc)
{
    if (!xddx_edid_monitor_prepare(index, &property_stage->monitor, ddc))
        property_stage->failed = true;
}
static int stage_property(int index, Atom atom, Atom type, int format, unsigned long length, pointer value)
{
    struct ddc_property_stage *s = property_stage;
    if (s->count == 2) {
        xfree(value); s->failed = true; return BadAlloc;
    }
    s->updates[s->count++] = (struct xddx_property_update){atom, type, format, length, value};
    return Success;
}
#define XA_INTEGER 19
#define xf86EdidMonitorSet stage_monitor
#define xf86RegisterRootWindowProperty stage_property
#include "gen/ddcProperty.c.inc"
#undef xf86EdidMonitorSet
#undef xf86RegisterRootWindowProperty

Bool xf86SetDDCproperties(ScrnInfoPtr screen, xf86MonPtr ddc)
{
    if (!screen || !ddc || !xddx_ddc_screen_valid(screen->scrnIndex) ||
        xf86Screens[screen->scrnIndex] != screen ||
        !xddx_edid_monitor_valid(screen->monitor) || property_stage) return FALSE;
    /* The public base-block API requires 128 readable bytes. Larger copies
     * need measured arena capacity, including EDID2's checksum fallback. */
    if (!(ddc->flags & MONITOR_DISPLAYID)) {
        if (!ddc->rawData || (ddc->ver.version != 1 && ddc->ver.version != 2) ||
            ddc->no_sections < 0 || ddc->no_sections > 255) return FALSE;
        unsigned long bytes = ddc->ver.version == 2 ? 256 : 128;
        if (ddc->flags & EDID_COMPLETE_RAWDATA) bytes = (1ul + ddc->no_sections) * 128;
        if (ddc->ver.version == 2 && bytes < 256) bytes = 256;
        unsigned long capacity = xddx_allocation_bytes(ddc->rawData);
        if ((capacity && capacity < bytes) || (bytes > 128 && capacity < bytes)) return FALSE;
    }
    /* fx-ddxintel: the platform's monitor catalogue receives the validated
     * base block first (it copies it); a refusal discards the optional
     * metadata and leaves monitor policy and properties unchanged. */
    if (ddc->rawData && !(ddc->flags & MONITOR_DISPLAYID) && xddx_current->sv->monitor_edid &&
        xddx_current->sv->monitor_edid(xddx_current->sv->ctx, ddc->rawData)) return FALSE;
    struct ddc_property_stage staged = {.monitor = *screen->monitor};
    staged.monitor.Modes = staged.monitor.Last = NULL;
    property_stage = &staged;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = (unsigned)screen->scrnIndex + 1;
    Bool success = set_ddc_properties(screen, ddc);
    xddx_current->alloc_owner = owner;
    property_stage = NULL;
    if (!success || staged.failed ||
        xddx_root_properties_set(screen->scrnIndex, staged.updates, staged.count) != Success) {
        for (unsigned i = 0; i < staged.count; i++) xfree(staged.updates[i].value);
        xddx_edid_modes_free(staged.monitor.Modes);
        return FALSE;
    }
    xddx_edid_monitor_commit(screen->monitor, &staged.monitor);
    return TRUE;
}
