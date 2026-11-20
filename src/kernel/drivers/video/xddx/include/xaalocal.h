/* CiukiOS X server service shim shared by the DDX ports (xddx). SPDX-License-Identifier: MIT */
#include "xddx_dix.h"
/* xaa/xaalocal.h (xorg-server 1.7.7): the bit-order helper xf86-video-tdfx
 * TDFXNonTEGlyphRenderer calls; xserver.c has its body. */
CARD32 XAAReverseBitOrder(CARD32 data);
