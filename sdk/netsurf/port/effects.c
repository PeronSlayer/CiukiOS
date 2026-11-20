/* SPDX-License-Identifier: MIT
 * fx-browser2-visual: see effects.h for the method and its sources.
 *
 * Sources:
 *  - Filter Effects Module Level 1, section 5 (filter functions) with the
 *    matrices of grayscale(), sepia(), saturate() and hue-rotate() and the
 *    transfer functions of contrast(), brightness(), invert() and opacity():
 *    https://www.w3.org/TR/filter-effects-1/#filter-functions
 *  - CSS Backgrounds 3, section 7.1.2: the shadow blur of radius B is a
 *    Gaussian blur of standard deviation B/2; three box blurs approximate it
 *    within 3 % (W3C Filter Effects 1, feGaussianBlur: three successive box
 *    blurs of width d = floor(s * 3 * sqrt(2 * pi) / 4 + 0.5)).
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "responsive.h"

/* fx-nsresponsive round 4: a large shadow or layer is many rows of
 * per-pixel work in one plot call; every 16th row is a UI slice point
 * (responsive.h; weak, so the host unit tests have none). */
static unsigned fx_slice_rows;

static inline int ifloor(float v)
{
	int i = (int) v;
	return v < (float) i ? i - 1 : i;
}

static inline float fclamp01(float v)
{
	return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* ---- rounded rectangles ---------------------------------------------------- */

void fx_rrect_normalise(struct fx_rrect *rr)
{
	float w = rr->x1 - rr->x0, h = rr->y1 - rr->y0, f = 1.0f, s;

	s = rr->r[0][0] + rr->r[1][0];
	if (s > w && s > 0.0f && w / s < f) f = w / s;
	s = rr->r[3][0] + rr->r[2][0];
	if (s > w && s > 0.0f && w / s < f) f = w / s;
	s = rr->r[0][1] + rr->r[3][1];
	if (s > h && s > 0.0f && h / s < f) f = h / s;
	s = rr->r[1][1] + rr->r[2][1];
	if (s > h && s > 0.0f && h / s < f) f = h / s;
	if (f < 1.0f)
		for (int c = 0; c < 4; c++) {
			rr->r[c][0] *= f;
			rr->r[c][1] *= f;
		}
}

/* Signed distance (negative inside) from the point to the rounded
 * rectangle's edge, first order for elliptical corners. */
static float rrect_distance(const struct fx_rrect *rr, float x, float y)
{
	int c = -1;
	float cx = 0, cy = 0, rx, ry;

	if (x < rr->x0 + rr->r[0][0] && y < rr->y0 + rr->r[0][1]) c = 0;
	else if (x > rr->x1 - rr->r[1][0] && y < rr->y0 + rr->r[1][1]) c = 1;
	else if (x > rr->x1 - rr->r[2][0] && y > rr->y1 - rr->r[2][1]) c = 2;
	else if (x < rr->x0 + rr->r[3][0] && y > rr->y1 - rr->r[3][1]) c = 3;
	if (c >= 0) {
		rx = rr->r[c][0];
		ry = rr->r[c][1];
		if (rx > 0.0f && ry > 0.0f) {
			cx = (c == 0 || c == 3) ? rr->x0 + rx : rr->x1 - rx;
			cy = (c == 0 || c == 1) ? rr->y0 + ry : rr->y1 - ry;
			float dx = (x - cx) / rx, dy = (y - cy) / ry;
			float e2 = dx * dx + dy * dy;
			if (e2 < 1e-6f)
				return -(rx < ry ? rx : ry);
			float e = sqrtf(e2);
			float g = sqrtf(dx * dx / (rx * rx) + dy * dy / (ry * ry));
			return (e - 1.0f) * e / g;
		}
	}
	float a = rr->x0 - x, b = x - rr->x1, d = rr->y0 - y, e = y - rr->y1;
	float m = a > b ? a : b;
	if (d > m) m = d;
	if (e > m) m = e;
	return m;
}

unsigned fx_rrect_coverage(const struct fx_rrect *rr, int px, int py)
{
	float d = rrect_distance(rr, (float) px + 0.5f, (float) py + 0.5f);
	float cover = fclamp01(0.5f - d);
	return (unsigned) (cover * 255.0f + 0.5f);
}

/* ---- shadows ---------------------------------------------------------------- */

/* One horizontal or vertical box blur pass of radius r over a w x h mask:
 * the window is clamped to the mask (outside = 0). */
static void box_pass(uint8_t *mask, int w, int h, int r, uint8_t *tmp, int vertical)
{
	int lines = vertical ? w : h, len = vertical ? h : w;
	int win = 2 * r + 1;
	for (int l = 0; l < lines; l++) {
		uint8_t *base = vertical ? mask + l : mask + (size_t) l * w;
		int step = vertical ? w : 1;
		uint32_t sum = 0;
		for (int i = 0; i < len; i++)
			tmp[i] = base[(size_t) i * step];
		for (int i = 0; i < r && i < len; i++)
			sum += tmp[i];
		for (int i = 0; i < len; i++) {
			if (i + r < len) sum += tmp[i + r];
			if (i - r - 1 >= 0) sum -= tmp[i - r - 1];
			base[(size_t) i * step] = (uint8_t) ((sum + (uint32_t) win / 2) / (uint32_t) win);
		}
	}
}

int fx_shadow(struct fx_surface *t, const int clip[4], const struct fx_rrect *shape,
		int blur_px, uint32_t rgb, int alpha, const struct fx_rrect *hole)
{
	if (alpha <= 0)
		return 0;
	if (alpha > 255) alpha = 255;
	/* Standard deviation B / 2; each of three passes has the box width
	 * d = floor(s * 3 * sqrt(2 pi) / 4 + 0.5), radius (d - 1) / 2. */
	int r = 0;
	if (blur_px > 0) {
		float s = (float) blur_px / 2.0f;
		int d = ifloor(s * 1.8799713f + 0.5f);
		r = d < 3 ? 1 : (d - 1) / 2;
	}
	int reach = 3 * r;
	/* work area: the shape and its blur, inside the clip and its blur reach */
	int x0 = ifloor(shape->x0) - reach, y0 = ifloor(shape->y0) - reach;
	int x1 = ifloor(shape->x1) + 1 + reach, y1 = ifloor(shape->y1) + 1 + reach;
	if (x0 < clip[0] - reach) x0 = clip[0] - reach;
	if (y0 < clip[1] - reach) y0 = clip[1] - reach;
	if (x1 > clip[2] + reach) x1 = clip[2] + reach;
	if (y1 > clip[3] + reach) y1 = clip[3] + reach;
	if (x1 <= x0 || y1 <= y0)
		return 0;
	long w = x1 - x0, h = y1 - y0;
	if (w * h > FX_SHADOW_AREA_MAX * 4L)
		return -1;
	uint8_t *mask = malloc((size_t) (w * h));
	uint8_t *tmp = r ? malloc((size_t) (w > h ? w : h)) : NULL;
	if (!mask || (r && !tmp)) {
		free(mask);
		free(tmp);
		return -1;
	}
	for (int y = 0; y < h; y++) {
		ciuki_turn_slice_every(&fx_slice_rows, 15);
		for (int x = 0; x < w; x++)
			mask[(size_t) y * w + x] = (uint8_t) fx_rrect_coverage(shape, x0 + x, y0 + y);
	}
	for (int pass = 0; pass < 3 && r; pass++) {
		box_pass(mask, (int) w, (int) h, r, tmp, 0);
		ciuki_turn_slice_every(&fx_slice_rows, 0);
		box_pass(mask, (int) w, (int) h, r, tmp, 1);
		ciuki_turn_slice_every(&fx_slice_rows, 0);
	}
	int cx0 = x0 > clip[0] ? x0 : clip[0], cy0 = y0 > clip[1] ? y0 : clip[1];
	int cx1 = x1 < clip[2] ? x1 : clip[2], cy1 = y1 < clip[3] ? y1 : clip[3];
	if (cx0 < 0) cx0 = 0;
	if (cy0 < 0) cy0 = 0;
	if (cx1 > t->w) cx1 = t->w;
	if (cy1 > t->h) cy1 = t->h;
	unsigned sr = (rgb >> 16) & 255, sg = (rgb >> 8) & 255, sb = rgb & 255;
	for (int y = cy0; y < cy1; y++) {
		uint32_t *row = t->px + (size_t) y * t->stride;
		ciuki_turn_slice_every(&fx_slice_rows, 15);
		for (int x = cx0; x < cx1; x++) {
			unsigned m = mask[(size_t) (y - y0) * w + (x - x0)];
			if (m == 0)
				continue;
			if (hole)
				m = m * (255u - fx_rrect_coverage(hole, x, y)) / 255u;
			unsigned a = m * (unsigned) alpha / 255u;
			if (a == 0)
				continue;
			uint32_t p = row[x];
			unsigned dr = (p >> t->rshift) & 255, dg = (p >> 8) & 255, db = (p >> t->bshift) & 255;
			dr = (sr * a + dr * (255 - a) + 127) / 255;
			dg = (sg * a + dg * (255 - a) + 127) / 255;
			db = (sb * a + db * (255 - a) + 127) / 255;
			row[x] = (dr << t->rshift) | (dg << 8) | (db << t->bshift);
		}
	}
	free(mask);
	free(tmp);
	return 0;
}

/* ---- filters --------------------------------------------------------------- */

struct fx_color {
	float m[9];		/* 3x3 colour matrix, row major */
	int has_m;
	int kind;		/* 0 matrix, contrast, brightness, invert */
	float amount;
};

static void matrix_apply(const float *m, float *r, float *g, float *b)
{
	float R = m[0] * *r + m[1] * *g + m[2] * *b;
	float G = m[3] * *r + m[4] * *g + m[5] * *b;
	float B = m[6] * *r + m[7] * *g + m[8] * *b;
	*r = fclamp01(R);
	*g = fclamp01(G);
	*b = fclamp01(B);
}

static void filter_matrix(const struct fx_filter_op *f, float *m)
{
	float a = f->amount, s;
	switch (f->type) {
	case FX_GRAYSCALE:
		s = 1.0f - fclamp01(a);
		m[0] = 0.2126f + 0.7874f * s; m[1] = 0.7152f - 0.7152f * s; m[2] = 0.0722f - 0.0722f * s;
		m[3] = 0.2126f - 0.2126f * s; m[4] = 0.7152f + 0.2848f * s; m[5] = 0.0722f - 0.0722f * s;
		m[6] = 0.2126f - 0.2126f * s; m[7] = 0.7152f - 0.7152f * s; m[8] = 0.0722f + 0.9278f * s;
		break;
	case FX_SEPIA:
		s = 1.0f - fclamp01(a);
		m[0] = 0.393f + 0.607f * s; m[1] = 0.769f - 0.769f * s; m[2] = 0.189f - 0.189f * s;
		m[3] = 0.349f - 0.349f * s; m[4] = 0.686f + 0.314f * s; m[5] = 0.168f - 0.168f * s;
		m[6] = 0.272f - 0.272f * s; m[7] = 0.534f - 0.534f * s; m[8] = 0.131f + 0.869f * s;
		break;
	case FX_SATURATE:
		m[0] = 0.213f + 0.787f * a; m[1] = 0.715f - 0.715f * a; m[2] = 0.072f - 0.072f * a;
		m[3] = 0.213f - 0.213f * a; m[4] = 0.715f + 0.285f * a; m[5] = 0.072f - 0.072f * a;
		m[6] = 0.213f - 0.213f * a; m[7] = 0.715f - 0.715f * a; m[8] = 0.072f + 0.928f * a;
		break;
	default: {	/* FX_HUE_ROTATE */
		float rad = a * 0.017453292f, c = cosf(rad), sn = sinf(rad);
		m[0] = 0.213f + c * 0.787f - sn * 0.213f;
		m[1] = 0.715f - c * 0.715f - sn * 0.715f;
		m[2] = 0.072f - c * 0.072f + sn * 0.928f;
		m[3] = 0.213f - c * 0.213f + sn * 0.143f;
		m[4] = 0.715f + c * 0.285f + sn * 0.140f;
		m[5] = 0.072f - c * 0.072f - sn * 0.283f;
		m[6] = 0.213f - c * 0.213f - sn * 0.787f;
		m[7] = 0.715f - c * 0.715f + sn * 0.715f;
		m[8] = 0.072f + c * 0.928f + sn * 0.072f;
	}
	}
}

/* Run the filter list over a straight colour (0..1); the alpha may change
 * (opacity()). */
static void filters_apply(const struct fx_composite *c, float (*mats)[9],
		float *r, float *g, float *b, float *a)
{
	for (unsigned i = 0; i < c->nfilters; i++) {
		const struct fx_filter_op *f = &c->filter[i];
		switch (f->type) {
		case FX_GRAYSCALE: case FX_SEPIA: case FX_SATURATE: case FX_HUE_ROTATE:
			matrix_apply(mats[i], r, g, b);
			break;
		case FX_CONTRAST:
			*r = fclamp01((*r - 0.5f) * f->amount + 0.5f);
			*g = fclamp01((*g - 0.5f) * f->amount + 0.5f);
			*b = fclamp01((*b - 0.5f) * f->amount + 0.5f);
			break;
		case FX_BRIGHTNESS:
			*r = fclamp01(*r * f->amount);
			*g = fclamp01(*g * f->amount);
			*b = fclamp01(*b * f->amount);
			break;
		case FX_INVERT: {
			float k = fclamp01(f->amount);
			*r = k * (1.0f - *r) + (1.0f - k) * *r;
			*g = k * (1.0f - *g) + (1.0f - k) * *g;
			*b = k * (1.0f - *b) + (1.0f - k) * *b;
			break;
		}
		case FX_OPACITY:
			*a *= fclamp01(f->amount);
			break;
		default:	/* FX_BLUR is not rendered */
			break;
		}
	}
}

/* ---- layer composition ---------------------------------------------------- */

struct fx_tap {
	unsigned pr, pg, pb, a;		/* premultiplied colour, alpha */
};

static inline struct fx_tap tap(const struct fx_surface *bk, const struct fx_surface *wh, int i, int j)
{
	struct fx_tap t = { 0, 0, 0, 0 };
	if (i < 0 || j < 0 || i >= bk->w || j >= bk->h)
		return t;
	uint32_t b = bk->px[(size_t) j * bk->stride + i];
	uint32_t w = wh->px[(size_t) j * wh->stride + i];
	unsigned br = (b >> bk->rshift) & 255, bg = (b >> 8) & 255, bb = (b >> bk->bshift) & 255;
	unsigned wr = (w >> wh->rshift) & 255, wg = (w >> 8) & 255, wb = (w >> wh->bshift) & 255;
	int loss = (int) (wr - br) + (int) (wg - bg) + (int) (wb - bb);
	int a = 255 - (loss + 1) / 3;
	t.a = a < 0 ? 0 : a > 255 ? 255 : (unsigned) a;
	/* the colour over black cannot exceed the alpha */
	t.pr = br > t.a ? t.a : br;
	t.pg = bg > t.a ? t.a : bg;
	t.pb = bb > t.a ? t.a : bb;
	return t;
}

int fx_composite_layer(struct fx_surface *t, const struct fx_surface *bk,
		const struct fx_surface *wh, const struct fx_composite *c)
{
	float a = c->m[0], b = c->m[1], cc = c->m[2], d = c->m[3], e = c->m[4], f = c->m[5];
	float det = a * d - b * cc;
	if (det > -1e-9f && det < 1e-9f)
		return -1;
	float ia = d / det, ib = -b / det, ic = -cc / det, id = a / det;
	float ie = -(ia * e + ic * f), jf = -(ib * e + id * f);
	/* destination bounding box of the layer */
	float lw = (float) bk->w, lh = (float) bk->h;
	float xs[4] = { e, a * lw + e, cc * lh + e, a * lw + cc * lh + e };
	float ys[4] = { f, b * lw + f, d * lh + f, b * lw + d * lh + f };
	float fx0 = xs[0], fx1 = xs[0], fy0 = ys[0], fy1 = ys[0];
	for (int i = 1; i < 4; i++) {
		if (xs[i] < fx0) fx0 = xs[i];
		if (xs[i] > fx1) fx1 = xs[i];
		if (ys[i] < fy0) fy0 = ys[i];
		if (ys[i] > fy1) fy1 = ys[i];
	}
	int x0 = ifloor(fx0), y0 = ifloor(fy0), x1 = ifloor(fx1) + 1, y1 = ifloor(fy1) + 1;
	if (x0 < c->clip[0]) x0 = c->clip[0];
	if (y0 < c->clip[1]) y0 = c->clip[1];
	if (x1 > c->clip[2]) x1 = c->clip[2];
	if (y1 > c->clip[3]) y1 = c->clip[3];
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > t->w) x1 = t->w;
	if (y1 > t->h) y1 = t->h;
	float mats[FX_FILTERS_MAX][9];
	for (unsigned i = 0; i < c->nfilters; i++) {
		int ty = c->filter[i].type;
		if (ty == FX_GRAYSCALE || ty == FX_SEPIA || ty == FX_SATURATE || ty == FX_HUE_ROTATE)
			filter_matrix(&c->filter[i], mats[i]);
	}
	int exact = fabsf(a - 1.0f) < 1e-4f && fabsf(d - 1.0f) < 1e-4f &&
			fabsf(b) < 1e-4f && fabsf(cc) < 1e-4f &&
			fabsf(e - (float) ifloor(e + 0.5f)) < 1e-3f &&
			fabsf(f - (float) ifloor(f + 0.5f)) < 1e-3f;
	int dx = ifloor(e + 0.5f), dy = ifloor(f + 0.5f);
	for (int y = y0; y < y1; y++) {
		uint32_t *row = t->px + (size_t) y * t->stride;
		ciuki_turn_slice_every(&fx_slice_rows, 15);
		for (int x = x0; x < x1; x++) {
			unsigned pr, pg, pb, al;
			int mu, mv;	/* layer pixel under the sample (mask) */
			if (exact) {
				int i = x - dx, j = y - dy;
				if (i < 0 || j < 0 || i >= bk->w || j >= bk->h)
					continue;
				struct fx_tap p = tap(bk, wh, i, j);
				pr = p.pr; pg = p.pg; pb = p.pb; al = p.a;
				mu = i; mv = j;
			} else {
				float u = ia * ((float) x + 0.5f) + ic * ((float) y + 0.5f) + ie;
				float v = ib * ((float) x + 0.5f) + id * ((float) y + 0.5f) + jf;
				if (u < -0.5f || v < -0.5f || u > lw + 0.5f || v > lh + 0.5f)
					continue;
				float uu = u - 0.5f, vv = v - 0.5f;
				int i0 = ifloor(uu), j0 = ifloor(vv);
				unsigned fxw = (unsigned) ((uu - (float) i0) * 256.0f);
				unsigned fyw = (unsigned) ((vv - (float) j0) * 256.0f);
				struct fx_tap p00 = tap(bk, wh, i0, j0), p10 = tap(bk, wh, i0 + 1, j0);
				struct fx_tap p01 = tap(bk, wh, i0, j0 + 1), p11 = tap(bk, wh, i0 + 1, j0 + 1);
				unsigned w00 = (256 - fxw) * (256 - fyw), w10 = fxw * (256 - fyw);
				unsigned w01 = (256 - fxw) * fyw, w11 = fxw * fyw;
				pr = (p00.pr * w00 + p10.pr * w10 + p01.pr * w01 + p11.pr * w11 + 32768) >> 16;
				pg = (p00.pg * w00 + p10.pg * w10 + p01.pg * w01 + p11.pg * w11 + 32768) >> 16;
				pb = (p00.pb * w00 + p10.pb * w10 + p01.pb * w01 + p11.pb * w11 + 32768) >> 16;
				al = (p00.a * w00 + p10.a * w10 + p01.a * w01 + p11.a * w11 + 32768) >> 16;
				mu = ifloor(u); mv = ifloor(v);
			}
			if (al == 0)
				continue;
			unsigned cover = 255;
			if (c->has_mask) {
				cover = fx_rrect_coverage(&c->mask, mu, mv);
				if (cover == 0)
					continue;
			}
			/* straight colour */
			unsigned sr = pr * 255u / al, sg = pg * 255u / al, sb = pb * 255u / al;
			if (sr > 255) sr = 255;
			if (sg > 255) sg = 255;
			if (sb > 255) sb = 255;
			float alpha = (float) al * (1.0f / 255.0f);
			if (c->nfilters) {
				float r = (float) sr * (1.0f / 255.0f), g = (float) sg * (1.0f / 255.0f),
					bl = (float) sb * (1.0f / 255.0f);
				filters_apply(c, mats, &r, &g, &bl, &alpha);
				sr = (unsigned) (r * 255.0f + 0.5f);
				sg = (unsigned) (g * 255.0f + 0.5f);
				sb = (unsigned) (bl * 255.0f + 0.5f);
			}
			unsigned da = (unsigned) (alpha * 255.0f + 0.5f);
			da = da * (unsigned) c->opacity / 255u;
			da = da * cover / 255u;
			if (da == 0)
				continue;
			uint32_t p = row[x];
			unsigned dr = (p >> t->rshift) & 255, dg = (p >> 8) & 255, db = (p >> t->bshift) & 255;
			dr = (sr * da + dr * (255 - da) + 127) / 255;
			dg = (sg * da + dg * (255 - da) + 127) / 255;
			db = (sb * da + db * (255 - da) + 127) / 255;
			row[x] = (dr << t->rshift) | (dg << 8) | (db << t->bshift);
		}
	}
	return 0;
}
