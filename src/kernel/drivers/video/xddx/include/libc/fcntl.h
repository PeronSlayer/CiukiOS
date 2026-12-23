/* No host file descriptors in native DDX. SPDX-License-Identifier: MIT */
#define O_RDONLY 0
/* Linux asm-generic/fcntl.h O_RDWR (fx-intelops round 3; fx-chromeh6 part 3:
 * the access mode xf86-video-modesetting 0.9.0 opens its DRM node with,
 * driver.c open_hw); the port's open names the native DRM personality's
 * file. */
#define O_RDWR 02
#define O_CLOEXEC 02000000
