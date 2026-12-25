/* OpenChrome's in-kernel DRI1 master, private to UNICHROM.CKM.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_MASTER_H
#define CIUKI_VIA_MASTER_H
#include "uc_via_drm.h"
struct uc_via_agp {
    void *ctx;
    int (*acquire)(void *);
    int (*release)(void *);
    int (*info)(void *, uint32_t *mode, uint32_t *base, uint16_t *vendor, uint16_t *device);
    int (*enable)(void *, uint32_t);
    int (*alloc)(void *, uint32_t bytes, uint32_t *handle);
    int (*bind)(void *, uint32_t handle, uint32_t offset);
    int (*unbind)(void *, uint32_t handle);
    int (*free)(void *, uint32_t handle);
};
struct uc_via_master_config {
    struct uc_via_platform platform;
    struct uc_via_agp agp;
    uint16_t device;
    uint32_t heap_first, heap_bytes;
    unsigned irq;
    bool defer_engine; /* complete DDX finish installs IRQ/ring after VT save */
};
struct uc_via_master;
struct uc_via_master *uc_via_master_start(const struct uc_via_master_config *);
int uc_via_master_stop(struct uc_via_master *);
struct uc_via_device *uc_via_master_device(struct uc_via_master *);
uint32_t uc_via_master_sarea_offset(void);
/* Kernel-only borrowed descriptor for the single xddx libdrm core. The
 * owner serializes calls and validates the captured generation, including
 * retirement. The binding pins the existing master; it creates no file. */
struct xddx_drm_ops;
struct uc_via_master_transport;
int uc_via_master_transport_bind(struct uc_via_master *, void *ctx, uint64_t generation,
    bool (*valid)(void *, uint64_t), const char *busid, struct uc_via_master_transport **);
int uc_via_master_transport_unbind(struct uc_via_master_transport *);
extern const struct xddx_drm_ops uc_via_master_drm_ops;
int uc_via_master_ddx_attach(void *transport, void *driver_private, size_t bytes);
int uc_via_master_ddx_retire(void *transport);
int uc_via_master_ddx_vt(void *transport, unsigned event);
int uc_via_master_transport_rebind(struct uc_via_master_transport *, uint64_t old_generation,
                                  uint64_t new_generation);
#endif
