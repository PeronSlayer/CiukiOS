/* SPDX-License-Identifier: LGPL-2.1-or-later. Private native playback API. */
#ifndef DU_METAFILE_H
#define DU_METAFILE_H
#include <stddef.h>
#include <stdint.h>
#define DU_META_BYTES (16u << 20)
#define DU_META_SIDE 2048u
#define DU_META_PIXELS (1024u * 1024u)
/* format 0: raw/placeable WMF; 3: serialized CF_METAFILEPICT; 14: EMF.
 * For raw WMF only, mode and extents can supply METAFILEPICT metadata.
 * A zero mode selects MM_ANISOTROPIC. Extents use the mode's units (HIMETRIC
 * suggested size/aspect ratio for modes 7/8). Zero extents infer the frame.
 * All outputs are reset on failure. Pixels are malloc'd top-down 00RRGGBB.
 * -EINVAL malformed, -ENOTSUP unsupported, -EFBIG bounded resource/work limit,
 * -ENOMEM allocation failure. Input bytes are never modified. */
int du_metafile_render(unsigned format, const void *bytes, size_t length,
                       int mode, int xext, int yext,
                       uint32_t **pixels, unsigned *width, unsigned *height);
/* Serialized CF_PALETTE LOGPALETTE: 1..256 labelled-by-position swatches. */
int du_palette_preview(const void *bytes, size_t length, uint32_t **pixels,
                       unsigned *width, unsigned *height);
#endif
