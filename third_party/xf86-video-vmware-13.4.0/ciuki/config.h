/* What the driver's autoconf run on an i386 host with xorg-server 1.7.7,
 * libpciaccess, and neither libdrm nor xatracker would have written
 * (config.h) for xf86-video-vmware 13.4.0, then the shared X server shim.
 * See ../PATCHES.md, items 1 and 2.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_VMWARE_CONFIG_H
#define CIUKI_VMWARE_CONFIG_H
#define PACKAGE "xf86-video-vmware"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-vmware/issues"
#define PACKAGE_NAME "xf86-video-vmware"
#define PACKAGE_STRING "xf86-video-vmware 13.4.0"
#define PACKAGE_TARNAME "xf86-video-vmware"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "13.4.0"
#define VERSION "13.4.0"
#define PACKAGE_VERSION_MAJOR 13
#define PACKAGE_VERSION_MINOR 4
#define PACKAGE_VERSION_PATCHLEVEL 0
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
/* configure.ac:75-90: PKG_CHECK_EXISTS xorg-server >= 1.1.0, 1.2.0, 1.4.99
 * and 1.7.0 succeed against 1.7.7; >= 1.12.0 (:92) does not. */
#define HAVE_XORG_SERVER_1_1_0 1
#define HAVE_XORG_SERVER_1_2_0 1
#define HAVE_XORG_SERVER_1_5_0 1
#define HAVE_XORG_SERVER_1_7_0 1
/* BUILD_VMWGFX stays undefined (configure.ac:116-153): the vmwgfx path needs
 * libdrm and xatracker >= 0.4.0 (Mesa's Gallium "xa" frontend) and, at run
 * time, the kernel module's KMS. CiukiOS has neither library and lead
 * decision D3 (2026-11-25) keeps the DDX legacy path as the 2D owner and
 * mode provider. vmware_bootstrap.c then hooks the legacy path
 * (VMwarePciProbe: vmwlegacy_hookup) and VMwarePreinitStub logs "Driver was
 * compiled without KMS- and 3D support." HAVE_LIBUDEV, HAVE_XA_2,
 * HAVE_LIBDRM_2_4_38/74/96, XFree86LOADER and DEBUG_LOGGING are undefined. */
#include "xddx_dix.h"
/* xorg-server misc.h/os.h include <stdlib.h>, <string.h> and <stdio.h> (atoi,
 * strncpy in vmware_common.c; memcpy, strlen, snprintf in vmware.c). */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
/* 13.4.0 calls the C library allocator (xorg-server 1.13 removed xalloc) and
 * mixes it with X server allocations (xnfcalloc'ed driverPrivate is released
 * with free() in VMWAREFreeRec). Both name the one X server heap of the port
 * (PATCHES.md item 3). ciuki/vmware_port.c undefines them before it includes
 * the platform service record, whose member is called free. */
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
