/* SPDX-License-Identifier: MIT
 * Shared copied-device adapter for native GL and WGL personalities. */
#ifndef CIUKI_MESA_DEVICE_H
#define CIUKI_MESA_DEVICE_H
#include "ciuki_mesa.h"
#ifdef CIUKI_MESA_PE
#define _WIN32 1
#endif
#include "../../src/kernel/include/ciuki/abi.h"
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
struct cm_device;
typedef int (*cm_exchange)(void *,struct ciuki_w32_render3d_args *,void *);
struct cm_device *cm_device_open(cm_exchange,void *,const struct ciuki_w32_render3d_args *);
struct cm_device *cm_device_probe(cm_exchange,void *,const struct ciuki_w32_render3d_args *);
void cm_device_close(struct cm_device *);
struct cm_context *cm_device_context(struct cm_device *,struct cm_context *,int,unsigned,unsigned);
int cm_device_present(struct cm_device *);
int cm_device_present_plane(struct cm_device *,unsigned);
int cm_device_present_window(struct cm_device *,unsigned,unsigned[4]);
int cm_device_matches(const struct cm_device *,const struct ciuki_w32_render3d_args *);
/* q3vid: follow the program's current lease. 1: the device's own lease;
 * 2: reopened on this new lease of the same layout (textures written again,
 * the family told: cm_driver.rebound); 0: lost, operations are discarded
 * until a later call succeeds (the lease is still activating or gone);
 * -1: another drawable layout, the program must create a new context. */
int cm_device_follow(struct cm_device *,const struct ciuki_w32_render3d_args *);
struct cm_device_status { int lost,error; unsigned rebinds; uint32_t token,generation; uint64_t replayed_bytes; };
void cm_device_state(const struct cm_device *,struct cm_device_status *);
int cm_device_can_follow(const struct cm_device *);
#endif
