/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, i686 profiles (both put compat/ciuki on their include
 * path): <sys/sysmacros.h> major/minor/makedev, which Mesa reaches under
 * MAJOR_IN_SYSMACROS (src/gallium/winsys/svga/drm/vmw_screen.c:40-41, 53-59:
 * the screen table keys on st_rdev; src/util/os_file.c and the loader).
 * Neither the SDK sysroot nor Wine's CRT headers have them. The encoding is
 * glibc's for a 32-bit dev_t (bits/sysmacros.h: major bits 8-19, minor bits
 * 0-7 and 20-31), which the PE descriptor layer's st_rdev (226 << 8,
 * platform/pe_files.c) and Linux's old DRM numbering follow. */
#ifndef CIUKI_GALLIUM_SYSMACROS_H
#define CIUKI_GALLIUM_SYSMACROS_H
#define major(dev) ((unsigned)((((unsigned long long)(dev)) >> 8) & 0xfffu))
#define minor(dev) ((unsigned)((((unsigned long long)(dev)) & 0xffu) | ((((unsigned long long)(dev)) >> 12) & 0xfff00u)))
#define makedev(ma, mi) ((((unsigned long long)(ma) & 0xfffu) << 8) | ((unsigned long long)(mi) & 0xffu) | \
                         (((unsigned long long)(mi) & 0xfff00u) << 12))
#endif
