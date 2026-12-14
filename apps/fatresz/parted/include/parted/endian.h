/* parted 3.6 include/parted/endian.h for the little-endian i686 target and
 * the x86-64 host tests (both little-endian: conversions are identities).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CIUKI_PED_ENDIAN_H
#define CIUKI_PED_ENDIAN_H
#include <stdint.h>
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the FAT resizer port assumes a little-endian target"
#endif
#define PED_LE16_TO_CPU(x) ((uint16_t) (x))
#define PED_CPU_TO_LE16(x) ((uint16_t) (x))
#define PED_LE32_TO_CPU(x) ((uint32_t) (x))
#define PED_CPU_TO_LE32(x) ((uint32_t) (x))
#define PED_LE64_TO_CPU(x) ((uint64_t) (x))
#define PED_CPU_TO_LE64(x) ((uint64_t) (x))
#endif
