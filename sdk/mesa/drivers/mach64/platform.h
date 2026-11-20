/* SPDX-License-Identifier: MIT
 * Only mach64 translation units see these platform/DSO symbol bindings.
 * The register map is private RAM (mach64.c), never client MMIO or DMA. */
#ifndef CM_MACH64_PLATFORM_H
#define CM_MACH64_PLATFORM_H
/* mach64_context.h tests MESA_LITTLE_ENDIAN (main/compiler.h) before any
 * Mesa header has defined it in seven of the driver's units (mach64_ioctl.c,
 * _dd.c, _lock.c, _screen.c, _span.c, _state.c, _tex.c include it first), so
 * it takes its big-endian branch and includes <byteswap.h>; on Linux glibc
 * ships that header and the swapping macros are only used under
 * ENABLE_PERF_BOXES, which hid the defect. Without <byteswap.h> (the PE
 * personality) the unit does not compile. compiler.h first: i686 is
 * little-endian, as the upstream intent. */
#include "main/compiler.h"
#define driDriverAPI cm_mach64_driDriverAPI
#define __driDriverExtensions cm_mach64_driDriverExtensions
#define __driConfigOptions cm_mach64_driConfigOptions
#define drmMap cm_mach64_map
void cm_mach64_span_access(int, int);
void *cm_mach64_span_pointer(int, unsigned, unsigned, unsigned);
#endif
