/* Bounds for the upstream VBIOS table reads, including sentinel scans.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
uint32_t ciuki_r128_bios(const unsigned char *,unsigned,unsigned);
#undef R128_BIOS8
#undef R128_BIOS16
#undef R128_BIOS32
#define R128_BIOS8(v) ciuki_r128_bios(info->VBIOS,(unsigned)(v),1)
#define R128_BIOS16(v) ciuki_r128_bios(info->VBIOS,(unsigned)(v),2)
#define R128_BIOS32(v) ciuki_r128_bios(info->VBIOS,(unsigned)(v),4)
