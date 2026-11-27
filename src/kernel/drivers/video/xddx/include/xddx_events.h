/* Native event and wrapped-FB declarations. SPDX-License-Identifier: MIT */
#ifndef XDDX_EVENTS_H
#define XDDX_EVENTS_H
#include "fb.h"
typedef void (*BlockHandlerProcPtr)(pointer, pointer, pointer);
typedef void (*WakeupHandlerProcPtr)(pointer, int, pointer);
Bool RegisterBlockAndWakeupHandlers(BlockHandlerProcPtr, WakeupHandlerProcPtr, pointer);
void RemoveBlockAndWakeupHandlers(BlockHandlerProcPtr, WakeupHandlerProcPtr, pointer);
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
#endif
