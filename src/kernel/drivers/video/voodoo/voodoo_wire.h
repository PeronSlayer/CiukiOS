/* SPDX-License-Identifier: MIT. Private copied protocol of the Voodoo
 * Graphics / Voodoo2 GL provider (fx-voodoo12), never installed.
 *
 * The client is the second GL module (Mesa 7.7.1 core + drivers/glide over
 * Glide3x sst1 or cvg with the CiukiOS store seam). The Glide init library
 * is not compiled in the client: its entry points that touch PCI
 * configuration, clocks, the DAC, video timing or the pass-through relay
 * become these requests to the kernel owner (voodoo_owner.c), which performs
 * the upstream sequences (voodoo_hw.c). Register, LFB and texture stores
 * become RECORDS (Glide sst1, and Glide cvg inside grLfbLock) or PACKETS
 * (Glide cvg command FIFO ring), verified before they reach the board. */
#ifndef CIUKI_VOODOO_WIRE_H
#define CIUKI_VOODOO_WIRE_H
#include <stdint.h>
/* Family number in ciuki_drm_info.driver: the next free value after
 * sdk/gallium/ciuki_gallium.h CG_FAMILY_I915 (14). */
#define CM_VOODOO_FAMILY 15u
enum {
    CM_VOODOO_QUERY = 0x50,    /* out: cm_voodoo_info (sst1InitGetDeviceInfo) */
    CM_VOODOO_OPEN,            /* in: cm_voodoo_open; out: cm_voodoo_info (MapBoard+Registers+VideoBuffers [+CmdFifo]) */
    CM_VOODOO_RECORDS,         /* in: cm_voodoo_submit, (address, value) pairs */
    CM_VOODOO_PACKETS,         /* in: cm_voodoo_submit, command FIFO packets (Voodoo2) */
    CM_VOODOO_RELAY,           /* in: cm_voodoo_relay (grSstControl / sst1InitVgaPassCtrl) */
    CM_VOODOO_READ,            /* in: cm_voodoo_read; out: RGB565 rows (grLfbReadRegion of the front buffer) */
    CM_VOODOO_GAMMA,           /* in: cm_voodoo_gamma (sst1InitGammaTable) */
    CM_VOODOO_IDLE,            /* sst1InitIdle */
    CM_VOODOO_CLOSE,           /* sst1InitShutdown */
};
struct cm_voodoo_info {
    uint32_t device, revision, dac, fbi_mb, tmus, tmu_mb[2];
    uint32_t width, height, refresh, ncol, naux, mem_offset;
    uint32_t fifo_start, fifo_bytes;   /* Voodoo2: the address Glide's local jump targets */
    uint32_t fullscreen, lost;
};
struct cm_voodoo_open { uint32_t width, height, refresh, ncol, naux, flags; };
#define CM_VOODOO_OPEN_FULLSCREEN 1u
struct cm_voodoo_submit { uint32_t words, flags; uint32_t data[]; };
struct cm_voodoo_relay { uint32_t fullscreen; };
struct cm_voodoo_read { uint32_t x, y, width, height; };
struct cm_voodoo_gamma { uint8_t red[32], green[32], blue[32]; };
#endif
