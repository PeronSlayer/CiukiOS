/* Compilation vocabulary for the unchanged fdlibm e_log.c.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_FDLIBM_H
#define XDDX_FDLIBM_H
#include <stdint.h>
typedef int32_t __int32_t;
typedef uint32_t __uint32_t;
#define __OBSOLETE_MATH 1
#define __ieee754_log xddx_log
#define rint xddx_rint
/* fdlibm's EXTRACT_WORDS/GET_HIGH_WORD/SET_HIGH_WORD, expressed through a
 * 64-bit union to avoid byte-order and strict-aliasing assumptions. */
#define EXTRACT_WORDS(hi, lo, x) do { union { double d; uint64_t u; } b_ = { .d = (x) }; (hi) = (int32_t)(b_.u >> 32); (lo) = (uint32_t)b_.u; } while (0)
#define GET_HIGH_WORD(hi, x) do { union { double d; uint64_t u; } b_ = { .d = (x) }; (hi) = (int32_t)(b_.u >> 32); } while (0)
#define SET_HIGH_WORD(x, hi) do { union { double d; uint64_t u; } b_ = { .d = (x) }; b_.u = (b_.u & UINT32_MAX) | ((uint64_t)(uint32_t)(hi) << 32); (x) = b_.d; } while (0)
#define INSERT_WORDS(x, hi, lo) do { union { double d; uint64_t u; } b_ = { .u = ((uint64_t)(uint32_t)(hi) << 32) | (uint32_t)(lo) }; (x) = b_.d; } while (0)
#endif
