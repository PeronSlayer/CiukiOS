/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: <sys/mman.h>. Anonymous mappings are
 * VirtualAlloc'd pages (sdk/gallium/platform/pe_files.c). Lead decision D6
 * (W^X): a mapping that asks for PROT_WRITE and PROT_EXEC together is
 * refused (MAP_FAILED, EACCES), so the runtime x86 code generators of the
 * Gallium auxiliary (rtasm_execmem.c) never get memory and translate falls
 * back to its generic path. Descriptor mappings: the libdrm personality
 * maps DRM descriptors itself (cg_drm_mmap); any other descriptor is ENODEV. */
#ifndef CIUKI_GALLIUM_PE_MMAN_H
#define CIUKI_GALLIUM_PE_MMAN_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void *)-1)
void *mmap(void *, size_t, int, int, int, long long); /* off_t (compat/pe/posix.h) */
int munmap(void *, size_t);
int mprotect(void *, size_t, int);
#ifdef __cplusplus
}
#endif
#endif
