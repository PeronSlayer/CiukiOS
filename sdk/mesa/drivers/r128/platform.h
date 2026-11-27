/* SPDX-License-Identifier: MIT
 * Only r128 translation units see these platform/DSO symbol bindings.
 * All buffers and register reads are private RAM, never client MMIO/DMA. */
#ifndef CM_R128_PLATFORM_H
#define CM_R128_PLATFORM_H
#define driDriverAPI cm_r128_driDriverAPI
#define __driDriverExtensions cm_r128_driDriverExtensions
#define __driConfigOptions cm_r128_driConfigOptions
#define drmMap cm_r128_map
#define drmMapBufs cm_r128_map_buffers
#define drmUnmapBufs cm_r128_unmap_buffers
#define drmDMA cm_r128_dma
#define drmCommandNone cm_r128_command_none
void cm_r128_span_access(int, int);
void *cm_r128_span_pointer(int, unsigned, unsigned, unsigned);
#endif
