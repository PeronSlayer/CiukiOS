/* SPDX-License-Identifier: MIT */
#ifndef VIA_DRM_REPLAY_H
#define VIA_DRM_REPLAY_H
#include <stdint.h>
#include <stddef.h>
#include "src/kernel/drivers/video/unichrome/mesa_drm.h"
void uc_replay_start(struct uc_mesa_config *, int agp, int irq);
int uc_replay_command(unsigned,void *,size_t);
int uc_replay_vblank(uint32_t wire[4]);
void uc_replay_finish(int require_ring);
struct uc_via_device;
struct uc_via_device *uc_replay_owner_start(uint32_t first,uint32_t bytes);
int uc_replay_owner_stop(void);
#endif
