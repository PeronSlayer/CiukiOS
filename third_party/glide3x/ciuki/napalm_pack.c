/* Authority checks for the original Glide final resolve packers.
 * Register/colour algorithms remain in the generated upstream unit.
 * SPDX-License-Identifier: MIT */
#include "napalm_pack.h"
#include "napalm_platform.h"
#include <limits.h>
void tdfx_napalm_up_pack(uint16_t *, uint32_t, uint32_t, uint32_t, void *, uint32_t, int, uint32_t, uint32_t);
int tdfx_port_napalm_pack(const struct tdfx_napalm_pixels *r, enum tdfx_napalm_format target,
                          bool dither, void *output, uint32_t pitch, size_t output_bytes)
{
    if (!r || !r->components || !output || !r->width || !r->height || r->shift > 3 ||
        (unsigned)r->source_format > TDFX_NAPALM_8888 || (unsigned)target > TDFX_NAPALM_8888) return -22;
    uint32_t cpp = target == TDFX_NAPALM_8888 ? 4u : 2u;
    uint64_t row = (uint64_t)r->width*cpp, source = (uint64_t)r->width*r->height*8u;
    uint64_t dest = (uint64_t)pitch*r->height;
    uintptr_t in = (uintptr_t)r->components, out = (uintptr_t)output;
    /* Original loops use int widths and stride*height. Bounds follow that
     * arithmetic and the owned allocations, without a display-size cap. */
    if (r->width > INT_MAX/8u || pitch > INT_MAX || dest > INT_MAX || row > pitch ||
        source > r->component_bytes || dest > output_bytes || source > UINTPTR_MAX-in ||
        dest > UINTPTR_MAX-out || (in < out+dest && out < in+source) || (in & 1u) ||
        (cpp == 2 && ((out | pitch) & 1u))) return -22;
    uint32_t maximum = 255u << r->shift;
    for (size_t i = 0; i < (size_t)(source/2u); i++) if (r->components[i] > maximum) return -22;
    /* h3defs.h SST_OVERLAY_PIXEL_RGB565U / RGB1555U / RGB32U. The source
     * attachment, not the current desktop overlay, selects the dither path. */
    static const uint32_t source_formats[] = {SST_OVERLAY_PIXEL_RGB565U, SST_OVERLAY_PIXEL_RGB1555U, SST_OVERLAY_PIXEL_RGB32U};
    static const uint32_t bits[] = {16,15,32};
    tdfx_napalm_up_pack((uint16_t *)(uintptr_t)r->components, r->width, r->height, pitch,
        output, bits[target], dither, r->shift, source_formats[r->source_format]);
    return 0;
}
