/* SPDX-License-Identifier: MIT
 * fx-i915 round 8, PE profile: free() and realloc() of the units that call
 * posix_memalign (libdrm 2.4.110 libdrm_intel; sdk/gallium/build.py forces
 * this header into their PE build only) go through the module's runtime
 * (platform/pe_runtime.c cg_pe_free, cg_pe_realloc), which releases a
 * posix_memalign block of an alignment above msvcrt's 8 bytes with
 * _aligned_free and gives every other block to msvcrt's free/realloc: the
 * C library's guarantee that free() releases what posix_memalign returned
 * (POSIX.1-2008). Function-like macros: a member named `free` (libdrm's
 * intel/mm.c struct mem_block) is not a call and stays as it is. */
#ifndef CIUKI_GALLIUM_PE_ALIGNED_FREE_H
#define CIUKI_GALLIUM_PE_ALIGNED_FREE_H
#include <stddef.h>
#include <stdlib.h>
void cg_pe_free(void *);
void *cg_pe_realloc(void *, size_t);
#define free(p) cg_pe_free(p)
#define realloc(p, n) cg_pe_realloc((p), (n))
#endif
