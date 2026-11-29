/* SPDX-License-Identifier: MIT
 * Private physical-display entry points. No process/SDK ABI. The existing
 * display reservation is held for every call and for use of current().
 * Keep native X/libdrm and private-kernel DRM vocabularies separate. */
#ifndef CIUKI_GPUHIST_DRI_PHYSICAL_H
#define CIUKI_GPUHIST_DRI_PHYSICAL_H
#include <stdint.h>
struct xddx;
struct dri1_server;
struct gpuhist_dri_transport;
struct gpuhist_dri_owner;
struct gpuhist_dri_owner_config;
/* Borrowed snapshot under the existing display reservation. It grants no
 * lease, mapping, storage budget or resource authority. Stop/release can
 * invalidate it; open rechecks the physical generation and native screen. */
struct gpuhist_dri_physical {
    struct xddx *port;
    void *register_token;
    uint32_t generation;
    uint32_t registers;
    uint32_t register_bytes;
    uint32_t framebuffer;
    uint32_t framebuffer_bytes;
    uint32_t visible_bytes;
    unsigned width;
    unsigned height;
    unsigned pitch;
    unsigned bpp;
    unsigned device;
    unsigned bus;
    unsigned slot;
    unsigned function;
    unsigned revision;   /* PCI revision ID (fx-tridentxp round 3: the Blade XP DMA length shift) */
};
#endif
