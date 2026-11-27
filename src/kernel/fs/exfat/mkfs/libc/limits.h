/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: <limits.h> of the mkfs.exfat port. The compiler's
 * freestanding limits.h defines MB_LEN_MAX as 1; the port's locale is UTF-8
 * (port.c wcrtomb writes up to 4 bytes), so it is glibc's 16 here, and
 * PATH_MAX is CiukiOS's (abi.h CIUKI_PATH_MAX, 1040 bytes; Linux has 4096):
 * libexfat's exfat_dir.c sizes its UTF-16 name buffers PATH_MAX + 2 units on
 * the stack, which with Linux's value exceeds the kernel's 4 KiB frame limit;
 * exFAT names have at most 255 units either way. ULONG_WIDTH (C23
 * 5.2.4.2.1, glibc limits.h) sizes libexfat.h's bitmap words. */
#ifndef CIUKI_MKFS_LIMITS_H
#define CIUKI_MKFS_LIMITS_H
#include_next <limits.h>
#undef MB_LEN_MAX
#define MB_LEN_MAX 16
#ifndef ULONG_WIDTH
#define ULONG_WIDTH (__SIZEOF_LONG__ * 8)
#endif
#undef PATH_MAX
#define PATH_MAX 1040
#endif
