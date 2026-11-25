/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, i686 profiles: Mesa 21.3.9 include/drm-uapi/drm.h and
 * libdrm's drm.h take their BSD branch (<sys/ioccom.h>) off Linux. The
 * encoding is Linux's asm-generic/ioctl.h one (the kernel's shared DRM layer
 * dispatches Linux request numbers): the classic recipe's header. */
#include "../../../../mesa/compat/sys/ioccom.h"
