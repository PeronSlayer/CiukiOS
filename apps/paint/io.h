/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_PAINT_IO_H
#define CIUKI_PAINT_IO_H
#include <stdint.h>
#define PAINT_MAX_AXIS 2048
#define PAINT_MAX_PIXELS (2048u * 1200u)
#define PAINT_PATH_MAX 1040
/* GIF (adaptive indexed, LZW) and JPEG join BMP8, BMP24 and PNG. */
#define PAINT_JPEG_DEFAULT_QUALITY 90
enum paint_format { PAINT_BMP8, PAINT_BMP24, PAINT_PNG, PAINT_GIF, PAINT_JPEG };
/* Opaque RGB words, 0x00RRGGBB; no picture palette. */
struct paint_image { int w, h; uint32_t *pixels; };
int paint_read_image(const char *, struct paint_image *);
int paint_write_image(const char *, enum paint_format, const struct paint_image *);
int paint_write_image_quality(const char *, enum paint_format, const struct paint_image *, int jpeg_quality);
#endif
