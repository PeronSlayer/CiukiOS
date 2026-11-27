/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: the nv2d owner's interface to the Linux v3.3 nouveau
 * DRM port (mesa/nv_mesa.h), DRM driver id 8 of the shared dispatcher.
 * While a client is open nouveau owns PFIFO, PGRAPH and instance memory:
 * begin hands them over (the owner idles its 2D engine, hides its cursor and
 * stops), end takes them back (the owner's own setup and DM9 comparison run
 * again). The owner's MMIO, heap mapping and quarantine stay authoritative. */
#ifndef CIUKI_NV_MESA_OWNER_H
#define CIUKI_NV_MESA_OWNER_H
#include <stdint.h>
#include "mesa/nv_mesa.h"
#define NV_MESA_DRIVER_ID 10u /* sdk/mesa/drivers/nouveau/wire.h CM_NOUVEAU_DRIVER_ID */
/* Client addressing limit of the shared device adapter (sdk/mesa/device.c). */
#define NV_MESA_INFO_LIMIT (32u * 1024u * 1024u)
struct render3d_service;
struct fb_device;
struct nv_mesa_owner {
    const struct nv_mesa_io *io;
    void *ctx;
    uint32_t generation;
    uint16_t pci_device;
    int ready;
    /* Fills the adapter part of the configuration (BARs, VRAM, heap and
     * its mapping, cookie, RAM budget, scanout pitch) and hands PFIFO,
     * PGRAPH and PRAMIN over. A failure leaves the 2D owner running. */
    int (*begin)(void *, struct nv_mesa_config *);
    /* Takes the engines back after nv_mesa_destroy (or a failed create);
     * nonzero quarantines. */
    int (*end)(void *, int lost);
    /* mesalock: one fbdev presenter 3D section (fbdev_render3d_enter) around
     * every DRM operation that reaches the engines (the hand-off and module
     * load of OPEN, CONTROL, PRESENT, POLL and the unload of CLOSE): the 2D
     * owner's stop, the cursor, LeaveVT and the DOS mode provider run under
     * the presenter. end (the 2D take-back, which probes under the
     * presenter itself) runs after the section. A refusal touched nothing.
     * NULL only in fixtures whose caller already serialises. */
    int (*enter)(void *);
    void (*leave)(void *);
};
extern const struct drm_driver nv_mesa_drm_driver;
#endif
