/* Private display-owner boundary, not a public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHROME_PORT_H
#define CIUKI_CHROME_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

/* The existing display owner supplies these leases; this port never binds
 * another device or starts a DRM master. Keep this record alive until destroy.
 * Checked map/I/O callbacks must independently enforce the same generation. */
struct chrome_platform {
    struct xddx_services services;
    uint64_t generation;
    bool (*lease_valid)(void *ctx, uint64_t generation);
};
struct chrome_port;
int chrome_port_open(const struct xddx_pci *, const struct chrome_platform *,
                     const struct xddx_option *, unsigned, struct chrome_port **);
int chrome_port_enter(struct chrome_port *, const struct xddx_layout *, const struct xddx_mode *);
int chrome_port_leave(struct chrome_port *);
int chrome_port_close(struct chrome_port *);
int chrome_port_destroy(struct chrome_port *);
int chrome_port_sync(struct chrome_port *);
int chrome_port_fill(struct chrome_port *, int, int, int, int, uint32_t);
int chrome_port_copy(struct chrome_port *, int, int, int, int, int, int);
const char *chrome_port_fault(const struct chrome_port *);
#endif
