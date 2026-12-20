/* Shared native DDX transport over an already bound Linux DRM provider.
 * Private kernel interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LINUXDRM_NATIVE_DDX_H
#define CIUKI_LINUXDRM_NATIVE_DDX_H
#include "linuxdrm.h"
#include "../xddx/include/xddx_drm.h"
#include "../../../include/ciuki/ckm_export.h"

struct linuxdrm_native_file;
struct linuxdrm_native {
    struct linuxdrm_native *next;
    void *identity;
    struct linuxdrm_device *device;
    struct linuxdrm_native_file *files;
    const char *driver, *busid;
    uint32_t pid, generation;
    uint32_t executions; /* guarded native callbacks retaining this owner */
    void *ctx;
    /* Called under the owner's existing display/DRM reservation. It checks
     * the same device/generation/leases and excludes firmware and CPU-front
     * access. The transport never creates a device or changes its owner. */
    int (*access)(void *, struct linuxdrm_device *, uint32_t generation);
    /* Publication/retirement can fail in the provider's outer operation
     * hook after its ioctl body returned. Preserve that owner's errno. */
    int (*result)(void *, int error);
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    struct linuxdrm_file_mapper mapper;
};
/* Copy a complete owner record to initially zeroed storage. Reconfiguration
 * and destruction refuse outstanding files/callbacks, including failed
 * unmap/close. */
CKM_EXPORT int linuxdrm_native_init(struct linuxdrm_native *, const struct linuxdrm_native *owner);
CKM_EXPORT int linuxdrm_native_fini(struct linuxdrm_native *);
extern const struct xddx_drm_ops linuxdrm_native_ddx_ops;
CKM_EXPORT const struct xddx_drm_ops *linuxdrm_native_ops(void);
/* A binding-specific opaque context; old contexts cannot open a rebound
 * owner whose storage has been reused. The caller retains no raw owner. */
CKM_EXPORT void *linuxdrm_native_context(struct linuxdrm_native *);
/* Readiness uses the same generation and hold gates as ioctl/read. */
int linuxdrm_native_ready(struct linuxdrm_native *, void *file);
/* fx-intelops round 4: the layer file behind a native file token (the
 * family module's i915 provider reads the X server's scanout by it). */
CKM_EXPORT struct linuxdrm_file *linuxdrm_native_layer_file(struct linuxdrm_native *, void *file);
#endif
