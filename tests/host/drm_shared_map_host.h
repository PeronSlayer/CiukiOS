/* SPDX-License-Identifier: MIT
 * fx-chromefin part 16: the host uaddr/physical-memory model of
 * drm_shared_map_host.c (production src/kernel/drivers/video/drm/shared_map.c
 * over real host views). */
#ifndef CIUKI_DRM_SHARED_MAP_HOST_H
#define CIUKI_DRM_SHARED_MAP_HOST_H
#include <stdint.h>
/* maps/unmaps/revokes: ua_map_shared/ua_munmap/ua_revoke_shared calls;
 * views: views mapped now; records: kmalloc blocks live (shared_map.c's
 * records; their dummy pages are kpages_alloc, the C heap here); last_base:
 * the address of the last view mapped. */
struct shm_host_counts { unsigned maps, unmaps, revokes, views; int records; uint32_t last_base; };
extern struct shm_host_counts shm_host;
/* The calling process's pid (proc_current, the record's pid check). */
void shm_host_init(uint32_t pid);
/* The bytes of a frame (a page of "physical memory"). */
unsigned char *shm_host_frame(uint32_t frame);
/* The frame page() answers now for page index of the view at base. */
int shm_host_view_frame(uint32_t base, uint32_t index, uint32_t *frame);
/* drm_shared_map_host_mem.c (no kernel headers): the memfd frames, a
 * 32-bit view range (part 17: first fit, the lowest free range, as uaddr.c
 * first_fit), one frame mapped at a view page, a range removed (its
 * addresses free again). */
void shm_mem_init(void);
uint32_t shm_mem_reserve(uint32_t bytes);
void shm_mem_install(uint32_t address, uint32_t frame);
void shm_mem_release(uint32_t base, uint32_t bytes);
/* The process's exit: every remaining view is removed and released. */
void shm_host_exit(void);
/* The kernel address of the module's SAREA given to drm_shared_map_create,
 * and its first frame (vmm_kernel_pte: address - KERNEL_VBASE). */
#define SHM_HOST_SAREA ((void *)(uintptr_t)0xc1000000u)
#define SHM_HOST_SAREA_FRAME 0x01000000u
#endif
