/* fx-usbstick forwarding shim (added with the lead's approval, 2026-11-22).
 * The unmodified Linux v6.12 include/linux/usb_usual.h, vendored in
 * third_party/linux-usb-storage/, includes <linux/usb/storage.h>; the kernel
 * and host compile lines search only src/kernel/include. This file supplies
 * the two Linux fixed-width type names that header uses (as defined by
 * Linux include/uapi/asm-generic/int-ll64.h and include/uapi/linux/types.h
 * without sparse annotations) and forwards to the vendored, byte-identical
 * copy. It defines nothing else. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LINUX_USB_STORAGE_SHIM_H
#define CIUKI_LINUX_USB_STORAGE_SHIM_H
typedef unsigned char __u8;
typedef unsigned int __u32;
typedef __u32 __le32;
#include "../../../../../third_party/linux-usb-storage/include/linux/usb/storage.h"
#endif
