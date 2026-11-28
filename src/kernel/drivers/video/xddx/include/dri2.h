/* Consumed DRI2 server interface (X.Org scheduling interface v4).
 * Private native server record, not an SDK ABI. SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI2_H
#define XDDX_DRI2_H
#include "xddx_dix.h"
#define DRI2INFOREC_VERSION 4
#define DRI2BufferFrontLeft 0
#define DRI2BufferBackLeft 1
#define DRI2BufferDepth 4
#define DRI2BufferDepthStencil 9
#define DRI2_EXCHANGE_COMPLETE 1
#define DRI2_BLIT_COMPLETE 2
#define DRI2_FLIP_COMPLETE 3
typedef struct {
    unsigned attachment, name, pitch, cpp, flags, format;
    void *driverPrivate;
} DRI2BufferRec, *DRI2BufferPtr;
typedef void (*DRI2SwapEventPtr)(ClientPtr, void *, int, CARD64, CARD64, CARD64);
typedef struct {
    unsigned version;
    int fd;
    const char *driverName, *deviceName;
    DRI2BufferPtr (*CreateBuffer)(DrawablePtr, unsigned, unsigned);
    void (*DestroyBuffer)(DrawablePtr, DRI2BufferPtr);
    void (*CopyRegion)(DrawablePtr, RegionPtr, DRI2BufferPtr, DRI2BufferPtr);
    void (*Wait)(WindowPtr, unsigned);
    Bool (*ScheduleSwap)(ClientPtr, DrawablePtr, DRI2BufferPtr, DRI2BufferPtr,
                         CARD64 *, CARD64, CARD64, DRI2SwapEventPtr, void *);
    Bool (*GetMSC)(DrawablePtr, CARD64 *, CARD64 *);
    int numDrivers;
    const char **driverNames;
    Bool (*ScheduleWaitMSC)(ClientPtr, DrawablePtr, CARD64, CARD64, CARD64);
} DRI2InfoRec, *DRI2InfoPtr;
Bool DRI2ScreenInit(ScreenPtr, DRI2InfoPtr);
void DRI2CloseScreen(ScreenPtr);
Bool DRI2CanFlip(DrawablePtr);
void DRI2SwapComplete(ClientPtr, DrawablePtr, unsigned, unsigned, unsigned,
                      int, DRI2SwapEventPtr, void *);
void DRI2WaitMSCComplete(ClientPtr, DrawablePtr, CARD64, unsigned, unsigned);
void DRI2BlockClient(ClientPtr, DrawablePtr);
/* Native DIX resources; these calls retain the drawable and all buffers
 * until queued swaps retire. Buffer records stay owned by the server. */
int xddx_dri2_create(DrawablePtr, ClientPtr);
int xddx_dri2_buffers(DrawablePtr, ClientPtr, const unsigned *attachments,
                      const unsigned *formats, unsigned count, DRI2BufferPtr *out);
int xddx_dri2_swap(DrawablePtr, ClientPtr, unsigned front, unsigned back,
                   CARD64 *target, CARD64 divisor, CARD64 remainder,
                   DRI2SwapEventPtr, void *);
int xddx_dri2_destroy(DrawablePtr, ClientPtr);
int xddx_dri2_busy(ScreenPtr);
#endif
