/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, i686 profiles: libdrm and the winsys include
 * <sys/ioctl.h>; every request goes through the libdrm personality's
 * drmIoctl (sdk/gallium/libdrm.c), never ioctl(2): neither the SDK's C
 * library nor msvcrt.dll has one, and the units that call ioctl() directly
 * get it bound to drmIoctl by sdk/gallium/drm_platform.h. As on Linux
 * (<sys/ioctl.h> -> <asm/ioctl.h>), the header gives the _IO* request
 * encoding (src/util/libsync.h:94-97 builds SYNC_IOC_* with _IOWR). */
#include "../../../../mesa/compat/sys/ioctl.h"
#include <sys/ioccom.h>
