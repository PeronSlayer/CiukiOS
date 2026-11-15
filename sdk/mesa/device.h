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
int cm_device_matches(const struct cm_device *,const struct ciuki_w32_render3d_args *);
#endif
