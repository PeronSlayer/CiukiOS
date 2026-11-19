/* fx-browser2-js round 4: text measurement in layout units (1/64 px).
 *
 * The layout engine (content/handlers/html/layout*.c) works in 1/64 px, the
 * unit of FreeType's 26.6 advances and of Blink's LayoutUnit.  These are the
 * font module's measurement and line splitting without the rounding to whole
 * pixels that the portable layout table (struct gui_layout_table) applies for
 * the toolkit's own widgets.  SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_FONT_LU_H
#define CIUKI_NETSURF_FONT_LU_H
#include <stddef.h>
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"

nserror ciuki_font_width_lu(const plot_font_style_t *style, const char *s, size_t n, int *width);
int ciuki_font_baseline_lu(const plot_font_style_t *style, int height);
int ciuki_font_baseline(const plot_font_style_t *style, int height);
nserror ciuki_font_split_lu(const plot_font_style_t *style, const char *s, size_t n, int x, size_t *offset, int *actual);

static inline nserror ciuki_lu_width(const struct gui_layout_table *table, const plot_font_style_t *style,
				     const char *s, size_t n, int *width)
{
	(void) table;
	return ciuki_font_width_lu(style, s, n, width);
}

static inline nserror ciuki_lu_split(const struct gui_layout_table *table, const plot_font_style_t *style,
				     const char *s, size_t n, int x, size_t *offset, int *actual)
{
	(void) table;
	return ciuki_font_split_lu(style, s, n, x, offset, actual);
}
#endif
