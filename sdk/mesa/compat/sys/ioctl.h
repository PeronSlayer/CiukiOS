/* SPDX-License-Identifier: MIT
 * radeon_bo_legacy.c includes <sys/ioctl.h> (absent from the CiukiOS SDK and
 * the Wine CRT headers) but issues every request through
 * the static libdrm personality (drmCommandWriteRead); no ioctl() exists. */
#ifndef CIUKI_MESA_IOCTL_H
#define CIUKI_MESA_IOCTL_H
#endif
