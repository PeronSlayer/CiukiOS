/* Private final packing boundary of Glide's original SLI/AA readback.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_GLIDE_NAPALM_PACK_H
#define CIUKI_GLIDE_NAPALM_PACK_H
#include "napalm.h"
struct tdfx_napalm_pixels {
    const uint16_t *components; /* B,G,R,A sums from original readback */
    size_t component_bytes;
    uint32_t width, height, shift;
    enum tdfx_napalm_format source_format;
};
/* No hardware access/allocation. Preserves row padding; every refusal
 * precedes the first output write. Components/output must be disjoint. */
int tdfx_port_napalm_pack(const struct tdfx_napalm_pixels *, enum tdfx_napalm_format target,
                          bool dither, void *output, uint32_t pitch, size_t output_bytes);
#endif
