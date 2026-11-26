/* Native mode-service declarations from xorg-server 1.7.7 xf86Modes.h.
 * Private kernel vocabulary; no RandR or X property server implied.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_MODES_H
#define CIUKI_XDDX_MODES_H
#include "xf86.h"
#include "xf86DDC.h"
#include "xorgVersion.h"
#include <stdio.h>
double xf86ModeHSync(const DisplayModeRec *);
double xf86ModeVRefresh(const DisplayModeRec *);
DisplayModePtr xf86DuplicateMode(const DisplayModeRec *);
void xf86SetModeDefaultName(DisplayModePtr);
Bool xf86ModesEqual(const DisplayModeRec *, const DisplayModeRec *);
Bool xf86ModeIsReduced(const DisplayModeRec *);
DisplayModePtr xf86ModesAdd(DisplayModePtr, DisplayModePtr);
DisplayModePtr xf86PruneDuplicateModes(DisplayModePtr);
void xf86ValidateModesSync(ScrnInfoPtr, DisplayModePtr, MonPtr);
DisplayModePtr xf86DDCGetModes(int, xf86MonPtr);
void xf86EdidMonitorSet(int, MonPtr, xf86MonPtr);
void xddx_decode_standard_timings(Uchar *, struct std_timings *, struct edid_version *, int);
DisplayModePtr xf86CVTMode(int, int, float, Bool, Bool);
DisplayModePtr xf86GTFMode(int, int, float, int, int);
char *XNFprintf(const char *, ...) _X_ATTRIBUTE_PRINTF(1, 2);
char *xnfstrdup(const char *);
#define SYNC_TOLERANCE 0.01
#endif
