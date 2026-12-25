/* Native DRI2 attachment numbers (wire ABI, not protocol implementation).
 * Consumed by ATI 6.14.6 radeon_dri2.c and X server 1.7.7 dri2.h.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_DRI2TOKENS_H
#define CIUKI_XDDX_DRI2TOKENS_H
#define DRI2BufferFrontLeft 0
#define DRI2BufferBackLeft 1
#define DRI2BufferFrontRight 2
#define DRI2BufferBackRight 3
#define DRI2BufferDepth 4
#define DRI2BufferStencil 5
#define DRI2BufferAccum 6
#define DRI2BufferFakeFrontLeft 7
#define DRI2BufferFakeFrontRight 8
#define DRI2BufferDepthStencil 9
#define DRI2BufferHiz 10 /* dri2proto 2.6 (xf86-video-intel configure.ac: dri2proto >= 2.6) */
#define DRI2DriverDRI 0
#define DRI2DriverVDPAU 1
#endif
