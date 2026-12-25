/* SPDX-License-Identifier: GPL-2.0-only
 * include/asm-generic/unaligned.h (Linux 6.1.100) for lib/xxhash.c: x86
 * permits unaligned loads; the accesses are the compiler's packed loads,
 * little-endian as the CPU. */
#ifndef CIUKI_CHROME9_ASM_UNALIGNED_H
#define CIUKI_CHROME9_ASM_UNALIGNED_H
#include <ciuki_chrome9_overlay.h>
#define __get_unaligned_t(type, ptr) ({ const struct { type x; } __packed *__pptr = (typeof(__pptr))(ptr); __pptr->x; })
#define __put_unaligned_t(type, val, ptr) do { struct { type x; } __packed *__pptr = (typeof(__pptr))(ptr); __pptr->x = (val); } while (0)
#define get_unaligned(ptr) __get_unaligned_t(typeof(*(ptr)), (ptr))
#define put_unaligned(val, ptr) __put_unaligned_t(typeof(*(ptr)), (val), (ptr))
static inline u16 get_unaligned_le16(const void *p) { return le16_to_cpu(__get_unaligned_t(__le16, p)); }
static inline u32 get_unaligned_le32(const void *p) { return le32_to_cpu(__get_unaligned_t(__le32, p)); }
static inline u64 get_unaligned_le64(const void *p) { return le64_to_cpu(__get_unaligned_t(__le64, p)); }
static inline void put_unaligned_le32(u32 val, void *p) { __put_unaligned_t(__le32, cpu_to_le32(val), p); }
static inline void put_unaligned_le64(u64 val, void *p) { __put_unaligned_t(__le64, cpu_to_le64(val), p); }
#endif
