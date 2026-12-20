/* The X server's DRI1 screen: xorg-server 1.7.7 hw/xfree86/dri/dri.c compiled
 * whole (gen/dri.c.inc; generate.py, PATCHES.md L2), with the platform
 * answers below. fx-intelops round 5 replaced the refusing DRIScreenInit
 * and the NULL-private entry points that stood here (round 4 and earlier):
 * the module's own definitions now serve every screen.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
#include <stdio.h>
/* xorg-server 1.7.7 is not -Wsign-compare clean, and dri.c carries a
 * drawable's XID as resource data (a pointer, 1280/1351/1367: widened and
 * narrowed back, the same value); the native fixtures' -Werror is kept for
 * this file's own definitions below (monitor.c does the same for its
 * pinned views). */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#include "gen/dri.c.inc"
#pragma GCC diagnostic pop

/* os/utils.c 1.7.7 line 173: the -nodri switch's flag (globals.h 101). The
 * server takes no command line; DRI is enabled, as an Xorg server started
 * without -extension XFree86-DRI. drimodule.c's ExtensionModule points at it. */
Bool noXFree86DRIExtension = FALSE;

/* hw/xfree86/common/xf86Config.c 1.7.7 configDRI 2238-2248 without a DRI
 * section (drip NULL): no device group, mode 0, no buffer list; dri.c's
 * dri_drm_get_perms hands these to libdrm's drmOpen through
 * DRIDRMServerInfo. The server reads no xorg.conf. */
confDRIRec xf86ConfigDRI = {.group = -1, .mode = 0, .bufs_count = 0, .bufs = NULL};

/* hw/xfree86/common/xf86VGAarbiter.c 1.7.7 1105-1113: the build without
 * libpciaccess's VGA arbiter (no HAVE_PCI_DEVICE_VGAARB_INIT). CiukiOS's
 * display core grants one display owner the legacy VGA decode, so no
 * second decoder can contend for it while a DRI screen runs. */
Bool xf86VGAarbiterAllowDRI(ScreenPtr pScreen)
{
    (void)pScreen;
    return TRUE;
}

/* hw/xfree86/os-support/shared/sigiostubs.c 1.7.7: the operating-system
 * layer of a platform without SIGIO. The server has no signals (the
 * kernel's display worker runs it), so no handler is installed: dri.c's
 * drmInstallSIGIOHandler answers 0 and DRIScreenInit refuses a driver that
 * asks for DRI_KERNEL_SWAP ("[drm] failed to setup DRM signal handler"),
 * as on any server without SIGIO. */
int xf86InstallSIGIOHandler(int fd, void (*f)(int, void *), void *closure)
{
    (void)fd; (void)f; (void)closure;
    return 0;
}
int xf86RemoveSIGIOHandler(int fd)
{
    (void)fd;
    return 0;
}

/* Native DRM providers must set this private errno slot for libdrm-style
 * failures. Host fixtures use their system errno; no TLS/global libc symbol
 * is interposed in the kernel. Calls are serialized by the display lease. */
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
