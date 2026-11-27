/* SPDX-License-Identifier: MIT
 * The 64-bit ioctl address must reach USERPTR validation intact on i686.
 * Compile-only: usable even when the sandbox cannot execute i386 adapters. */
#include <ciuki_radeon_kms_ldrm.h>

_Static_assert(sizeof(unsigned long) == 4, "exercise the i686 narrowing boundary");
_Static_assert(sizeof(untagged_addr((u64)0)) == sizeof(u64), "preserve the ioctl address width");
_Static_assert(untagged_addr(0x140000000ULL) == 0x140000000ULL, "do not alias a valid low address");
_Static_assert(untagged_addr(0xffffffff00000000ULL) == 0xffffffff00000000ULL, "preserve all high bits");
