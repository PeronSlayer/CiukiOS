/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 8: the interface between i915_aperture_host.c (host C
 * library side) and i915_aperture_host.h (kernel side). No system or
 * CiukiOS header. */
#ifndef CIUKI_I915_APERTURE_HOST_API_H
#define CIUKI_I915_APERTURE_HOST_API_H
#include <stdint.h>
struct aph_ops {
    /* The frame of page `index` of the adapter's mapping record: the
     * adapter's, or (absent: a revoke) the owner's fault path; *kernel 1
     * when that ran. 0 or -errno. */
    int (*frame)(void *map, uint32_t index, uint32_t *frame, int *kernel);
    /* `n` bytes at `off` of the frame through the CPU's path (the
     * aperture: GTT and fence). 0 or -1. */
    int (*rw)(uint32_t frame, uint32_t off, uint8_t *buf, uint32_t n, int write);
    int (*is_aperture)(uint32_t frame);
};
struct aph_stats {
    unsigned maps, unmaps, live, loads, writebacks, written_bytes, kernel_faults, revoked_pages, aperture_pages;
    const char *failure;
};
void aph_init(const struct aph_ops *);
int aph_map(void *map, uint32_t pages, uint32_t prot, uint32_t *address, void **cookie);
void aph_revoke(void *cookie, uint32_t first, uint32_t count);
void *aph_unmap(void *cookie);          /* the adapter's record back */
void aph_sync(void);
const struct aph_stats *aph_stats(void);
#endif
