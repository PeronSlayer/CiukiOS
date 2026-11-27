/* NVIDIA family module's private port entry points. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NOUVEAU_PORT_H
#define CIUKI_NOUVEAU_PORT_H
#include "xddx_port.h"
int nouveau_ddx_open(const struct xddx_pci *, const struct xddx_services *,
                     const struct xddx_option *, unsigned, struct xddx **);
int nouveau_ddx_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int nouveau_ddx_leave(struct xddx *);
int nouveau_ddx_destroy(struct xddx *);
int nouveau_ddx_sync(struct xddx *);
int nouveau_ddx_fill(struct xddx *, int, int, int, int, uint32_t);
int nouveau_ddx_copy(struct xddx *, int, int, int, int, int, int);
const char *nouveau_ddx_fault(const struct xddx *);
#endif
