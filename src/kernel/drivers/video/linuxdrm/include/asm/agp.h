/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: arch/x86/include/asm/agp.h for the shared Linux DRM
 * layer. map_page_into_agp/unmap_page_from_agp change no attribute (the
 * pages stay write-back, doc 12.4); flush_agp_cache() is the agpgart
 * port's write-back of the CPU caches (wbinvd) through the AGP seam. */
#ifndef CIUKI_LINUXDRM_ASM_AGP_H
#define CIUKI_LINUXDRM_ASM_AGP_H
#include <ciuki_linuxdrm.h>
void ldrm_agp_flush(void);
#define map_page_into_agp(page) ((void)(page))
#define unmap_page_from_agp(page) ((void)(page))
#define flush_agp_cache() ldrm_agp_flush()
#endif
