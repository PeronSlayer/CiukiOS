/* The server's one DRI2 interface (private native server record, not an SDK
 * ABI). Declarations follow xorg-server 1.7.7 hw/xfree86/dri2/dri2.h (buffer
 * records, CreateBuffer/DestroyBuffer/CopyRegion/Wait, DRI2Connect,
 * DRI2Authenticate, drawables, GetBuffers[WithFormat], CopyRegion, Version)
 * and, for the version-4 scheduling interface, xorg-server 1.9.0
 * hw/xfree86/dri2/dri2.h (ScheduleSwap, GetMSC, ScheduleWaitMSC, numDrivers,
 * driverNames in that order; SwapComplete, WaitMSCComplete, BlockClient,
 * CanFlip). DRI2INFOREC_VERSION is 4: version 5 (AuthMagic) is not offered,
 * authentication is the port's dri2_auth hook. A version-3 record (or a
 * version-4 record without a scheduler: ATI 6.14.6 compiles its scheduler out
 * without HAVE_LIST_H) is accepted as 1.9.0 DRI2ScreenInit accepts it, and
 * its swaps are blits (1.9.0 DRI2SwapBuffers "Old DDX ... just blit").
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI2_H
#define XDDX_DRI2_H
#include "xddx_dix.h"
#include <X11/extensions/dri2tokens.h>
#define DRI2INFOREC_VERSION 4
#define DRI2_EXCHANGE_COMPLETE 1
#define DRI2_BLIT_COMPLETE 2
#define DRI2_FLIP_COMPLETE 3
typedef unsigned int xddx_dri2_magic_t; /* drm.h drm_magic_t */
typedef struct {
    unsigned int attachment;
    unsigned int name;
    unsigned int pitch;
    unsigned int cpp;
    unsigned int flags;
    unsigned int format;
    void *driverPrivate;
} DRI2BufferRec, *DRI2BufferPtr;
typedef DRI2BufferRec DRI2Buffer2Rec, *DRI2Buffer2Ptr;
typedef void (*DRI2SwapEventPtr)(ClientPtr, void *, int, CARD64, CARD64, CARD64);
typedef DRI2BufferPtr (*DRI2CreateBuffersProcPtr)(DrawablePtr, unsigned int *, int);
typedef void (*DRI2DestroyBuffersProcPtr)(DrawablePtr, DRI2BufferPtr, int);
typedef void (*DRI2CopyRegionProcPtr)(DrawablePtr, RegionPtr, DRI2BufferPtr, DRI2BufferPtr);
typedef void (*DRI2WaitProcPtr)(WindowPtr, unsigned int);
typedef DRI2BufferPtr (*DRI2CreateBufferProcPtr)(DrawablePtr, unsigned int, unsigned int);
typedef void (*DRI2DestroyBufferProcPtr)(DrawablePtr, DRI2BufferPtr);
typedef int (*DRI2ScheduleSwapProcPtr)(ClientPtr, DrawablePtr, DRI2BufferPtr, DRI2BufferPtr,
                                       CARD64 *, CARD64, CARD64, DRI2SwapEventPtr, void *);
typedef int (*DRI2GetMSCProcPtr)(DrawablePtr, CARD64 *, CARD64 *);
typedef int (*DRI2ScheduleWaitMSCProcPtr)(ClientPtr, DrawablePtr, CARD64, CARD64, CARD64);
typedef struct {
    unsigned int version;
    int fd;
    const char *driverName;
    const char *deviceName;
    DRI2CreateBufferProcPtr CreateBuffer;
    DRI2DestroyBufferProcPtr DestroyBuffer;
    DRI2CopyRegionProcPtr CopyRegion;
    DRI2WaitProcPtr Wait;
    /* added in version 4 */
    DRI2ScheduleSwapProcPtr ScheduleSwap;
    DRI2GetMSCProcPtr GetMSC;
    DRI2ScheduleWaitMSCProcPtr ScheduleWaitMSC;
    unsigned int numDrivers;
    const char * const *driverNames;
} DRI2InfoRec, *DRI2InfoPtr;
Bool DRI2ScreenInit(ScreenPtr, DRI2InfoPtr);
void DRI2CloseScreen(ScreenPtr);
Bool DRI2Connect(ScreenPtr, unsigned int driverType, int *fd, const char **driverName,
                 const char **deviceName);
Bool DRI2Authenticate(ScreenPtr, xddx_dri2_magic_t);
int DRI2CreateDrawable(DrawablePtr);
void DRI2DestroyDrawable(DrawablePtr);
DRI2BufferPtr *DRI2GetBuffers(DrawablePtr, int *width, int *height, unsigned int *attachments,
                              int count, int *out_count);
int DRI2CopyRegion(DrawablePtr, RegionPtr, unsigned int dest, unsigned int src);
void DRI2Version(int *major, int *minor);
DRI2BufferPtr *DRI2GetBuffersWithFormat(DrawablePtr, int *width, int *height,
                                        unsigned int *attachments, int count, int *out_count);
Bool DRI2CanFlip(DrawablePtr);
void DRI2SwapComplete(ClientPtr, DrawablePtr, int frame, unsigned int tv_sec, unsigned int tv_usec,
                      int type, DRI2SwapEventPtr, void *);
void DRI2WaitMSCComplete(ClientPtr, DrawablePtr, int frame, unsigned int tv_sec, unsigned int tv_usec);
void DRI2BlockClient(ClientPtr, DrawablePtr);
/* Native DIX resources (fx-ddxnouveau): a client's DRI2 drawable on a
 * tracked pixmap. These calls retain the drawable and all buffers until
 * queued swaps retire. Buffer records stay owned by the server. */
int xddx_dri2_create(DrawablePtr, ClientPtr);
int xddx_dri2_buffers(DrawablePtr, ClientPtr, const unsigned *attachments,
                      const unsigned *formats, unsigned count, DRI2BufferPtr *out);
int xddx_dri2_swap(DrawablePtr, ClientPtr, unsigned front, unsigned back,
                   CARD64 *target, CARD64 divisor, CARD64 remainder,
                   DRI2SwapEventPtr, void *);
int xddx_dri2_destroy(DrawablePtr, ClientPtr);
int xddx_dri2_busy(ScreenPtr);
#endif
