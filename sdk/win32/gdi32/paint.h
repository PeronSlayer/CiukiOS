/* Private metadata for one outer, serialized GDI operation.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef GDI_PAINT_H
#define GDI_PAINT_H
#include <ciuki/abi.h>
extern struct ciuki_w32_paint_call gdi_paint;
BOOL gdi_paint_enabled(void);
void gdi_paint_source(struct dc *);
void gdi_paint_raster(struct dc *, RECT, struct dc *, const struct w32_dib *,
                      int, int, DWORD, HBRUSH);
void gdi_paint_bitmap(const struct bitmap *, const struct w32_dib *, int);
void gdi_paint_surface(const struct w32_dib *,const struct w32_dib *,RECT);
#endif
