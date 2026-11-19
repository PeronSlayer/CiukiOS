/* SPDX-License-Identifier: MIT
 * fx-browser2-visual: raster effects of the framebuffer plotter.
 *
 *  - rounded rectangles with anti-aliased edges (CSS Backgrounds 3 section 5);
 *  - outer box shadows with Gaussian-like blur from three box passes
 *    (CSS Backgrounds 3 section 7.1; the specification's blur radius B is a
 *    Gaussian of standard deviation B / 2);
 *  - composition of an offscreen layer with an affine transform, a rounded
 *    mask, CSS filter functions and a group opacity (CSS Transforms 1,
 *    Filter Effects 1 section 5, CSS Color 4 section 3.2).
 *
 * A layer is painted twice by the ordinary plotters, on black and on white.
 * With P_b the pixel over black and P_w the pixel over white, the alpha of
 * the layer is 1 - (P_w - P_b) / 255 and its premultiplied colour is P_b.
 * No plotter needs to know about alpha, and every plotter operation (text,
 * bitmaps, polygons) composes exactly as it would on the page.
 *
 * Pure C on 32-bit pixels, host-testable; the surfaces belong to the caller.
 */
#ifndef CIUKI_NETSURF_EFFECTS_H
#define CIUKI_NETSURF_EFFECTS_H
#include <stdint.h>

/* A 32-bit surface: 0x00RRGGBB (rshift 16, bshift 0) or 0x00BBGGRR (0, 16). */
struct fx_surface {
	uint32_t *px;
	int w, h;
	int stride;		/* pixels per row */
	int rshift, bshift;
};

/* A rounded rectangle, edges at x0 <= x < x1, y0 <= y < y1 (real numbers),
 * radii r[corner][0] horizontal and r[corner][1] vertical for the corners
 * top-left, top-right, bottom-right, bottom-left. */
struct fx_rrect {
	float x0, y0, x1, y1;
	float r[4][2];
};

/* Scale the radii down so that adjacent radii fit the sides
 * (CSS Backgrounds 3 section 5.5). */
void fx_rrect_normalise(struct fx_rrect *rr);

/* Coverage 0..255 of the pixel (px, py) by the rounded rectangle. */
unsigned fx_rrect_coverage(const struct fx_rrect *rr, int px, int py);

enum fx_filter {
	FX_GRAYSCALE = 1, FX_SEPIA, FX_SATURATE, FX_CONTRAST, FX_BRIGHTNESS,
	FX_INVERT, FX_OPACITY, FX_HUE_ROTATE, FX_BLUR
};

struct fx_filter_op {
	int type;
	float amount;		/* 1.0 = 100 %; degrees for hue-rotate */
};

#define FX_FILTERS_MAX 4

struct fx_composite {
	/* layer pixel position (u, v) to target: x = a*u + c*v + e,
	 * y = b*u + d*v + f (CSS Transforms 1: the 2D matrix a b c d e f) */
	float m[6];
	int opacity;			/* 0..255 */
	unsigned nfilters;
	struct fx_filter_op filter[FX_FILTERS_MAX];
	int has_mask;
	struct fx_rrect mask;		/* in layer coordinates */
	int clip[4];			/* target x0, y0, x1, y1 (x1, y1 exclusive) */
};

/* Compose the layer on the target.  The two surfaces have the layer's size.
 * Returns 0, or -1 for a singular matrix (nothing drawn). */
int fx_composite_layer(struct fx_surface *target,
		const struct fx_surface *on_black,
		const struct fx_surface *on_white,
		const struct fx_composite *c);

/* An outer shadow: the shape blurred by blur_px (0 = hard), drawn only where
 * the rounded rectangle \a hole is not (the border box), in colour 0xRRGGBB
 * (always as the target's channel order is taken from the surface) with
 * alpha 0..255.  Returns 0, or -1 when the work area exceeds the bound or
 * memory is short (the caller draws nothing). */
int fx_shadow(struct fx_surface *target, const int clip[4],
		const struct fx_rrect *shape, int blur_px,
		uint32_t rgb, int alpha, const struct fx_rrect *hole);

/* Largest work area, in pixels, of one shadow mask. */
#define FX_SHADOW_AREA_MAX (1024 * 1024)

#endif
