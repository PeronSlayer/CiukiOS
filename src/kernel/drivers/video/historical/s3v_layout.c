/* SPDX-License-Identifier: MIT
 * ViRGE off-screen layout planner (round 18, decision 4). Memory map, low to high:
 *   [0, visible)           front buffer (the display)
 *   [back, back + buffer)  shared back buffer
 *   [depth, depth + buffer) shared 16-bit depth buffer (stride = pitch, S3 databook DB019-B 19.4 Z_STRIDE)
 *   [texture, +texture_bytes) texture heap
 *   [end, vram)            the page holding the 1 KiB hardware cursor (never lent to 3D)
 * Original s3v_driver.c computes texOffset = (cursor - texSize + 0xfff) & ~0xfff and likewise depth and
 * back, i.e. it rounds up where it must round down. Here the heap is placed below the last full
 * page before the cursor and each buffer below the previous one, all exact multiples of a page. */
#include "s3v_layout.h"

unsigned gpuhist_s3v_layout_buffer_bytes(unsigned pitch, unsigned height)
{
    uint64_t bytes = (uint64_t)pitch * height;
    bytes = (bytes + (GPUHIST_S3V_PAGE - 1)) & ~(uint64_t)(GPUHIST_S3V_PAGE - 1);
    return bytes > 0x400000u ? 0 : (unsigned)bytes;
}

int gpuhist_s3v_layout_plan(const struct gpuhist_s3v_plan_request *r, struct gpuhist_s3v_layout *out)
{
    if (!r || !out) return -22;
    if ((r->vram_bytes != 0x200000u && r->vram_bytes != 0x400000u) || r->cpp != 2 ||
        !r->width || r->width > GPUHIST_S3V_MAX_WIDTH || !r->height || r->height > GPUHIST_S3V_MAX_WIDTH ||
        r->pitch < r->width * 2 || r->pitch > 4096 || (r->pitch & 7))
        return -22;
    unsigned visible = r->pitch * r->height;                   /* <= 4096 * 1024: no overflow */
    unsigned buffer = gpuhist_s3v_layout_buffer_bytes(r->pitch, r->height);
    if (!buffer) return -22;
    /* The last page that does not contain any cursor byte. */
    unsigned end = (r->vram_bytes - GPUHIST_S3V_CURSOR_BYTES) & ~(GPUHIST_S3V_PAGE - 1);
    unsigned fixed = 2 * buffer;                               /* back + depth */
    if (visible > end || fixed > end - visible) return -28;
    unsigned room = end - visible - fixed;                     /* what the heap can have */
    unsigned want = r->texture_bytes;
    if (want) {
        want &= ~(GPUHIST_S3V_PAGE - 1);
        if (want < GPUHIST_S3V_TEXTURE_MIN || want > room) return -28;
    } else {
        /* the original defaults ("hard coded for optimal performance at 16 bit") */
        want = r->vram_bytes == 0x200000u ? 248u * 1024u : 640u * 1024u;
        if (want > room) want = room & ~(GPUHIST_S3V_PAGE - 1);
        if (want < GPUHIST_S3V_TEXTURE_MIN) return -28;
    }
    out->texture_bytes = want;
    out->texture = end - want;
    out->depth = out->texture - buffer;
    out->back = out->depth - buffer;
    return 0;
}
