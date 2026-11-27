/* SPDX-License-Identifier: GPL-2.0-only
 * Linux/x86 ROM helpers accept byte-packed firmware fields. Express their
 * little-endian loads without the original C alignment assumptions, so the
 * same production code also runs under UBSan. Forced after nouveau_drv.h
 * for original nouveau units; the pinned header itself stays unchanged.
 */
#ifndef CIUKI_NV_BIOS_ACCESS_H
#define CIUKI_NV_BIOS_ACCESS_H
#include "drmP.h"
#include "nouveau_drv.h"
_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the nouveau personality targets x86");
static inline u16 ciuki_nv_rom16(const void *p)
{ u16 v; __builtin_memcpy(&v, p, sizeof(v)); return le16_to_cpu(v); }
static inline u32 ciuki_nv_rom32(const void *p)
{ u32 v; __builtin_memcpy(&v, p, sizeof(v)); return le32_to_cpu(v); }
static inline u64 ciuki_nv_rom64(const void *p)
{ u64 v; __builtin_memcpy(&v, p, sizeof(v)); return v; }
#undef ROM16
#undef ROM32
#undef ROM64
#define ROM16(x) ciuki_nv_rom16(&(x))
#define ROM32(x) ciuki_nv_rom32(&(x))
#define ROM64(x) ciuki_nv_rom64(&(x))
#endif
