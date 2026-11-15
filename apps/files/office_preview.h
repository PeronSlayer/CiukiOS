/* SPDX-License-Identifier: MIT -- private Files worker provider. */
#ifndef FILES_OFFICE_PREVIEW_H
#define FILES_OFFICE_PREVIEW_H
#include <stddef.h>
#include <stdint.h>
/* Returns a malloc'd 64 x 64 ARGB image, or NULL. The raster callback accepts
 * JPEG bytes and applies the same limits as ordinary image thumbnails. */
uint32_t *files_office_thumbnail(const void *, size_t,
                               uint32_t *(*raster)(const unsigned char *, size_t));
#endif
