/* Pinned DRI1 record helpers; the full screen/GLX provider is absent.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
#include <stdio.h>
#include "gen/dri.c.inc"

/* This refusal precedes all Radeon DRM/GART/CP work. No fd, screen hook,
 * SAREA, GLX visual or ownership is published. Do not advertise a full DRI
 * module merely because its version/record utilities are present. */
Bool DRIScreenInit(ScreenPtr screen, DRIInfoPtr info, int *fd)
{
    (void)screen; (void)info; (void)fd;
    return FALSE;
}

/* Native DRM providers must set this private errno slot for libdrm-style
 * failures. Host fixtures use their system errno; no TLS/global libc symbol
 * is interposed in the kernel. Calls are serialized by the display lease. */
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
