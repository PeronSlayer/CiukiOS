/* Private native DRI1 declarations; no X client resources or provider.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI_H
#define XDDX_DRI_H
#include "xddx.h"
#include "xf86drm.h"
#include "GL/glxint.h"
#define _XF86DRI_SERVER_
#include "dri.h"
#include "sarea.h"
int *xddx_errno_location(void);
int xddx_dri1_available(void);
void xddx_dri1_reset(void);
int xddx_dri1_busy(void);
#endif
