/* Shared DDX resource services, using the existing registry and VMM.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_RESOURCES_H
#define CIUKI_XDDX_RESOURCES_H
#include <ciuki/registry.h>
#include "../../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
struct xddx_resource {
    int handle;
    gen_t generation;
    void *window;
    volatile uint8_t *mapped;
    uint32_t physical,bytes;
};
CKM_EXPORT bool xddx_extent(uint32_t,uint32_t);
CKM_EXPORT bool xddx_resource_valid(const struct xddx_resource *);
CKM_EXPORT int xddx_claim(struct xddx_resource *,enum res_type,uint32_t,uint32_t,const char *);
CKM_EXPORT int xddx_map(struct xddx_resource *,bool framebuffer);
CKM_EXPORT int xddx_release(struct xddx_resource *,registry_idle_proof_fn);
#endif
