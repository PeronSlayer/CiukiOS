/* Native event and wrapped-FB declarations. SPDX-License-Identifier: MIT */
#ifndef XDDX_EVENTS_H
#define XDDX_EVENTS_H
#include "fb.h"
/* BlockHandlerProcPtr, WakeupHandlerProcPtr and their registry: xddx_dix.h. */
extern CallbackListPtr FlushCallback;
typedef void (*SetupWrapProcPtr)(ReadMemoryProcPtr *, WriteMemoryProcPtr *, DrawablePtr);
typedef void (*FinishWrapProcPtr)(DrawablePtr);
Bool wfbScreenInit(ScreenPtr, pointer, int, int, int, int, int, int,
                    SetupWrapProcPtr, FinishWrapProcPtr);
GCPtr GetScratchGC(unsigned, ScreenPtr);
void FreeScratchGC(GCPtr);
void ValidateGC(DrawablePtr, GCPtr);
extern ClientPtr serverClient;
#define M_ANY 0
#define DixWriteAccess (1u << 1)
int dixLookupDrawable(DrawablePtr *, XID, ClientPtr, Mask, Mask);
/* Run one serialized native dispatch pass; handlers may remove themselves. */
int xddx_events_dispatch(void);
void xddx_events_release(ScrnInfoPtr);
/* The registry's owner release (owner ~0: every handler), shared with the
 * legacy DIX (xddx_legacy_release/reset); refused during a dispatch. */
void xddx_events_release_owner(unsigned long owner);
/* One block (registration order) or wakeup (reverse order) pass, as
 * dixutils.c BlockHandler/WakeupHandler; no-op inside another pass. */
void xddx_events_block(OSTimePtr, pointer);
void xddx_events_wakeup(int, pointer);
#endif
