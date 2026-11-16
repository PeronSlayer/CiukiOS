/* Shared DDX resource services, using the existing registry and VMM.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_RESOURCES_H
#define CIUKI_XDDX_RESOURCES_H
#include <ciuki/registry.h>
struct xddx_resource {
    int handle;
    gen_t generation;
    void *window;
    volatile uint8_t *mapped;
    uint32_t physical,bytes;
};
bool xddx_extent(uint32_t,uint32_t);
bool xddx_resource_valid(const struct xddx_resource *);
int xddx_claim(struct xddx_resource *,enum res_type,uint32_t,uint32_t,const char *);
int xddx_map(struct xddx_resource *,bool framebuffer);
int xddx_release(struct xddx_resource *,registry_idle_proof_fn);
#endif
