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
#endif
