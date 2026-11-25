/* Optional X/Linux services unavailable on CiukiOS. Shared native profile.
 * These return refusal, never claim to initialize a second display owner.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "fbdevhw.h"
static void unavailable(void)
{ if (xddx_current && !xddx_current->fault) xddx_current->fault = "linux_fbdev_unavailable"; }
Bool fbdevHWInit(ScrnInfoPtr s, struct pci_device *p, char *device) { unavailable(); return FALSE; }
int fbdevHWGetVidmem(ScrnInfoPtr s) { unavailable(); return 0; }
void *fbdevHWMapMMIO(ScrnInfoPtr s) { unavailable(); return NULL; }
void *fbdevHWMapVidmem(ScrnInfoPtr s) { unavailable(); return NULL; }
Bool fbdevHWModeInit(ScrnInfoPtr s, DisplayModePtr m) { unavailable(); return FALSE; }
void fbdevHWSave(ScrnInfoPtr s) { unavailable(); }
void fbdevHWUseBuildinMode(ScrnInfoPtr s) { unavailable(); }
Bool fbdevHWEnterVT(int index, int flags) { unavailable(); return FALSE; }
static Bool switch_mode(int index, DisplayModePtr m, int flags) { unavailable(); return FALSE; }
static void adjust(int index, int x, int y, int flags) { unavailable(); }
static void leave(int index, int flags) { unavailable(); }
static ModeStatus valid(int index, DisplayModePtr m, Bool verbose, int flags) { unavailable(); return MODE_BAD; }
static void palette(ScrnInfoPtr s, int count, int *indices, LOCO *colors, VisualPtr v) { unavailable(); }
xf86SwitchModeProc *fbdevHWSwitchModeWeak(void) { return switch_mode; }
xf86AdjustFrameProc *fbdevHWAdjustFrameWeak(void) { return adjust; }
xf86LeaveVTProc *fbdevHWLeaveVTWeak(void) { return leave; }
xf86ValidModeProc *fbdevHWValidModeWeak(void) { return valid; }
xf86LoadPaletteProc *fbdevHWLoadPaletteWeak(void) { return palette; }
Bool xf86CheckPciMemBase(struct pci_device *p, memType base)
{
    if (!p || !base) return FALSE;
    for (unsigned i=0;i<6;i++) if (p->regions[i].base_addr == base && !p->regions[i].is_IO) return TRUE;
    return FALSE;
}
void xf86DisableRandR(void) { unavailable(); }
