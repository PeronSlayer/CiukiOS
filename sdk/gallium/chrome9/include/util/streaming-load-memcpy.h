/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: Mesa 26.2.2 src/util/streaming-load-memcpy.c
 * util_streaming_load_memcpy: SSE4.1 MOVNTDQA when the CPU has it and the
 * two pointers are co-aligned, memcpy otherwise. The 21.3.9 core has the
 * SSE4.1 body as _mesa_streaming_load_memcpy (src/mesa/main/
 * streaming-load-memcpy.c, libmesa_sse41: host profile only, USE_SSE41);
 * the i686 profiles omit that library and the CPU baseline has no SSE4.1,
 * where 26.2.2 takes memcpy too. */
#ifndef CHROME9_STREAMING_LOAD_MEMCPY_H
#define CHROME9_STREAMING_LOAD_MEMCPY_H
#include <stdint.h>
#include <string.h>
#ifdef USE_SSE41
#include "util/u_cpu_detect.h"
void _mesa_streaming_load_memcpy(void *restrict dst, void *restrict src, size_t len);
#endif
static inline void
util_streaming_load_memcpy(void *restrict dst, void *restrict src, size_t len)
{
#ifdef USE_SSE41
   if (((uintptr_t)dst & 15) == ((uintptr_t)src & 15) && util_get_cpu_caps()->has_sse4_1) {
      _mesa_streaming_load_memcpy(dst, src, len);
      return;
   }
#endif
   memcpy(dst, src, len);
}
#endif
