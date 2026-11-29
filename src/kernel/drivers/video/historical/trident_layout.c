/* SPDX-License-Identifier: MIT
 * Trident layout check (round 18, decision 4): the arithmetic of trident_dri.c, evaluated with
 * 64-bit intermediates and refused where it overlaps the front buffer or the last page. */
#include "trident_layout.h"

int gpuhist_trident_layout_plan(const struct gpuhist_trident_plan_request *r, struct gpuhist_trident_layout *out)
{
    if (!r || !out || (r->bpp != 16 && r->bpp != 32) || !r->display_width || r->display_width > 4096 ||
        !r->virtual_y || r->virtual_y > 4096 || !r->visible_bytes ||
        r->vram_bytes <= GPUHIST_TRIDENT_LAST_PAGE || r->vram_bytes > 0x10000000u)
        return -22;
    uint64_t cpp = r->bpp / 8u;
    uint64_t b = (uint64_t)r->display_width * cpp * r->virtual_y;      /* B, not rounded (upstream) */
    uint64_t top = (uint64_t)r->vram_bytes - GPUHIST_TRIDENT_LAST_PAGE;  /* depth + B */
    if (b < r->visible_bytes || 2 * b > top || top - 2 * b < r->visible_bytes) return -28;
    out->buffer_bytes = (unsigned)b;
    out->depth = (unsigned)(top - b);
    out->back = (unsigned)(top - 2 * b);
    out->pitch = r->display_width * (unsigned)cpp;
    out->cpp = (unsigned)cpp;
    uint64_t texture = ((uint64_t)r->visible_bytes + 4095u) & ~4095ull;
    uint64_t heap = texture < out->back ? (out->back - texture) & ~4095ull : 0;
    if (heap > GPUHIST_TRIDENT_TEXTURE_MAX) heap = GPUHIST_TRIDENT_TEXTURE_MAX;
    out->texture = heap >= GPUHIST_TRIDENT_TEXTURE_MIN ? (unsigned)texture : 0;
    out->texture_bytes = heap >= GPUHIST_TRIDENT_TEXTURE_MIN ? (unsigned)heap : 0;
    return 0;
}
