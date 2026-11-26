/* SPDX-License-Identifier: MIT
 * Private D5 building block for the historical s3v port. No ioctl is admitted
 * by this helper, and it does not execute hardware. Input must be a kernel
 * copy; the eventual owner supplies trusted colour-only state and surfaces.
 * Texture, depth, arbitrary register/state packets and DMA control are refused.
 * A complete family verifier/owner still needs the other documented gates. */
#ifndef CIUKI_HISTORICAL_S3V_VERIFY_H
#define CIUKI_HISTORICAL_S3V_VERIFY_H
#include <stdint.h>
int gpuhist_s3v_verify_triangle(const uint32_t *copy, unsigned words,
                                unsigned width, unsigned height);
/* Private kernel-owner snapshot, pinned throughout verification/execution.
 * This is NOT a client screen/SAREA record. Only the original 5631 engine's
 * colour grammar is supported here; textures/depth and other IDs refuse. */
struct gpuhist_s3v_binding {
    unsigned owner;
    unsigned generation;
    unsigned surface_owner;
    unsigned surface_generation;
    unsigned device;
    unsigned width;
    unsigned height;
    unsigned framebuffer_bytes;
    unsigned offset;
    unsigned bytes;
    unsigned pitch;
    unsigned cpp;
    unsigned x1;
    unsigned y1;
    unsigned x2;
    unsigned y2;
};
/* Full copied stream, including mandatory state: a bare geometry packet
 * cannot inherit another context's destination/stride/command. No writes,
 * leases or mappings. Caller separately authenticates the hardware context
 * and snapshots/converts SAREA; no SAREA field grants resource authority. */
int gpuhist_s3v_verify_stream(const struct gpuhist_s3v_binding *,
                            const uint32_t *copy, unsigned words);
#endif
