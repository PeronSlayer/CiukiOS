/* CiukiOS X server service shim shared by the DDX ports (xddx). SPDX-License-Identifier: MIT */
#include "xddx_dix.h"
/* mi/miline.h (xorg-server 1.7.7): octant bits of XAA's Bresenham lines. */
#ifndef XDDX_MILINE_OCTANTS
#define XDDX_MILINE_OCTANTS
#define XDECREASING 4
#define YDECREASING 2
#define YMAJOR 1
#endif
/* mi/miline.h (xorg-server 1.7.7): the octant masks a driver passes to
 * miSetZeroLineBias (xf86-video-tdfx TDFXAccelInit). */
#ifndef XDDX_MILINE_BIAS
#define XDDX_MILINE_BIAS
#define OCTANT1 (1 << (YDECREASING))
#define OCTANT2 (1 << (YDECREASING|YMAJOR))
#define OCTANT3 (1 << (XDECREASING|YDECREASING|YMAJOR))
#define OCTANT4 (1 << (XDECREASING|YDECREASING))
#define OCTANT5 (1 << (XDECREASING))
#define OCTANT6 (1 << (XDECREASING|YMAJOR))
#define OCTANT7 (1 << (YMAJOR))
#define OCTANT8 (1 << (0))
/* mi/miline.h 54: the bias miScreenInit sets (mi/miscrinit.c 291). */
#define DEFAULTZEROLINEBIAS (OCTANT2 | OCTANT3 | OCTANT4 | OCTANT5)
/* The pinned mi/miscrinit.c 305-313 (ciuki/fbmi/miscrinit.c). */
void miSetZeroLineBias(ScreenPtr pScreen, unsigned int bias);
#endif
