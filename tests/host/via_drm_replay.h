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
struct uc_via_master;
struct uc_via_master *uc_replay_native_master(void);
void uc_replay_native_fail_allocation(unsigned countdown);
int uc_replay_owner_stop(void);
/* In-kernel DDX requests on the actual existing master, not the client
 * wire decoder (native pointers and asynchronous DMA sync handles). */
int uc_replay_native_command(unsigned, void *);
void *uc_replay_native_alloc(size_t);
void uc_replay_native_free(void *);
void *uc_replay_native_vram(void);
uint64_t uc_replay_native_now(void);
void uc_replay_sleep_hook(void (*hook)(void));
void uc_replay_native_drain(void);
int uc_replay_native_ring_ready(void);
struct uc_via_device *uc_replay_display_start(uint16_t device,uint32_t fb_bus,
    uint32_t mmio_bus,uint32_t vram,uint32_t first,uint32_t bytes);
void uc_replay_client_open(const struct uc_mesa_config *);
void uc_replay_client_close(void);
uint32_t uc_replay_register_read(uint32_t);
void uc_replay_register_write(uint32_t,uint32_t);
void uc_replay_progress(unsigned microseconds);
void uc_replay_recovery_hang(bool recover_on_start);
void uc_replay_recovery_drop_marker(bool);
void uc_replay_park_obstruction(unsigned);
void uc_replay_ensure_irq(void);
#endif
