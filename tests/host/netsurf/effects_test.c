/* fx-browser2-visual: raster effects (sdk/netsurf/port/effects.c).
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdk/netsurf/port/effects.h"

static struct fx_surface make(int w, int h, uint32_t fill)
{
	struct fx_surface s = { calloc((size_t) w * h, 4), w, h, w, 16, 0 };
	for (int i = 0; i < w * h; i++) s.px[i] = fill;
	return s;
}

static unsigned ch(uint32_t p, int shift) { return (p >> shift) & 255; }

static void test_rrect(void)
{
	struct fx_rrect rr = { 0, 0, 40, 40, { { 10, 10 }, { 10, 10 }, { 10, 10 }, { 10, 10 } } };
	assert(fx_rrect_coverage(&rr, 20, 20) == 255);
	assert(fx_rrect_coverage(&rr, 0, 0) == 0);          /* the cut corner */
	assert(fx_rrect_coverage(&rr, 39, 39) == 0);
	assert(fx_rrect_coverage(&rr, 20, 0) == 255);       /* a straight edge */
	assert(fx_rrect_coverage(&rr, 2, 3) > 0 && fx_rrect_coverage(&rr, 2, 3) < 255);
	struct fx_rrect big = { 0, 0, 20, 20, { { 40, 40 }, { 40, 40 }, { 40, 40 }, { 40, 40 } } };
	fx_rrect_normalise(&big);                           /* 40 + 40 > 20: scaled to 10 */
	assert(big.r[0][0] > 9.99f && big.r[0][0] < 10.01f);
	/* a circle of radius 10 covers about pi * 100 pixels */
	struct fx_rrect circle = { 0, 0, 20, 20, { { 10, 10 }, { 10, 10 }, { 10, 10 }, { 10, 10 } } };
	double area = 0;
	for (int y = 0; y < 20; y++) for (int x = 0; x < 20; x++) area += fx_rrect_coverage(&circle, x, y) / 255.0;
	assert(area > 308 && area < 320);
	printf("PASS rounded rectangle coverage (circle area %.1f)\n", area);
}

static void test_shadow(void)
{
	int clip[4] = { 0, 0, 100, 100 };
	struct fx_surface t = make(100, 100, 0xffffff);
	struct fx_rrect shape = { 40, 40, 60, 60, { { 0 } } }, hole = { 30, 30, 50, 50, { { 0 } } };
	/* hard shadow, offset by (10, 10) under a box: only outside the box */
	assert(fx_shadow(&t, clip, &shape, 0, 0xff0000, 255, &hole) == 0);
	assert(t.px[45 * 100 + 55] == 0xff0000);            /* shadow, outside the box */
	assert(t.px[45 * 100 + 45] == 0xffffff);            /* inside the box: nothing */
	assert(t.px[20 * 100 + 20] == 0xffffff);
	/* blur: symmetric, fades, and its total is about the shape's area */
	struct fx_surface b = make(100, 100, 0xffffff);
	struct fx_rrect c = { 40, 40, 60, 60, { { 0 } } };
	assert(fx_shadow(&b, clip, &c, 10, 0x000000, 255, NULL) == 0);
	double dark = 0;
	for (int i = 0; i < 100 * 100; i++) dark += (255 - ch(b.px[i], 8)) / 255.0;
	assert(dark > 380 && dark < 420);
	assert(ch(b.px[50 * 100 + 50], 8) < 20);            /* centre is dark */
	assert(ch(b.px[50 * 100 + 30], 8) > 235);           /* far left still light */
	assert(ch(b.px[50 * 100 + 35], 8) == ch(b.px[50 * 100 + 64], 8) || 
	       abs((int) ch(b.px[50 * 100 + 35], 8) - (int) ch(b.px[50 * 100 + 64], 8)) <= 1);
	/* an enormous shape is refused, not drawn */
	struct fx_rrect huge = { -100000, -100000, 100000, 100000, { { 0 } } };
	struct fx_surface h = make(100, 100, 0xffffff);
	int huge_clip[4] = { -100000, -100000, 100000, 100000 };
	assert(fx_shadow(&h, huge_clip, &huge, 10, 0, 255, NULL) == -1);
	free(t.px); free(b.px); free(h.px);
	printf("PASS shadows: hard, blurred (total %.1f), bounded\n", dark);
}

/* A layer painted twice: colour (r,g,b) with alpha a on a base. */
static void layer(struct fx_surface *bk, struct fx_surface *wh, int w, int h,
		unsigned r, unsigned g, unsigned b, unsigned a)
{
	*bk = make(w, h, 0); *wh = make(w, h, 0xffffff);
	for (int i = 0; i < w * h; i++) {
		bk->px[i] = ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255);
		wh->px[i] = (((r * a + 255 * (255 - a)) / 255) << 16) | (((g * a + 255 * (255 - a)) / 255) << 8) |
				((b * a + 255 * (255 - a)) / 255);
	}
}

static void test_composite(void)
{
	struct fx_surface bk, wh, t = make(40, 40, 0x808080);
	struct fx_composite c;
	memset(&c, 0, sizeof(c));
	c.m[0] = 1; c.m[3] = 1; c.m[4] = 10; c.m[5] = 5; c.opacity = 255;
	c.clip[2] = 40; c.clip[3] = 40;
	layer(&bk, &wh, 10, 10, 255, 0, 0, 255);
	assert(fx_composite_layer(&t, &bk, &wh, &c) == 0);
	assert(t.px[5 * 40 + 10] == 0xff0000 && t.px[14 * 40 + 19] == 0xff0000);
	assert(t.px[4 * 40 + 10] == 0x808080 && t.px[5 * 40 + 9] == 0x808080 && t.px[5 * 40 + 20] == 0x808080);
	/* half opacity */
	struct fx_surface t2 = make(40, 40, 0x000000);
	c.opacity = 128;
	fx_composite_layer(&t2, &bk, &wh, &c);
	unsigned r = ch(t2.px[8 * 40 + 12], 16);
	assert(r >= 127 && r <= 129);
	/* a half-transparent layer: alpha is recovered from the two passes */
	free(bk.px); free(wh.px);
	layer(&bk, &wh, 10, 10, 0, 0, 255, 128);
	struct fx_surface t3 = make(40, 40, 0x000000);
	c.opacity = 255;
	fx_composite_layer(&t3, &bk, &wh, &c);
	unsigned b3 = ch(t3.px[8 * 40 + 12], 0);
	assert(b3 >= 126 && b3 <= 130);
	/* filters: grayscale(1) of pure red is the luma 0.2126; invert(1) */
	free(bk.px); free(wh.px);
	layer(&bk, &wh, 10, 10, 255, 0, 0, 255);
	struct fx_surface t4 = make(40, 40, 0x000000);
	c.nfilters = 1; c.filter[0].type = FX_GRAYSCALE; c.filter[0].amount = 1.0f;
	fx_composite_layer(&t4, &bk, &wh, &c);
	unsigned gr = ch(t4.px[8 * 40 + 12], 16);
	assert(gr >= 53 && gr <= 55 && ch(t4.px[8 * 40 + 12], 8) == gr && ch(t4.px[8 * 40 + 12], 0) == gr);
	struct fx_surface t5 = make(40, 40, 0x000000);
	c.filter[0].type = FX_INVERT;
	fx_composite_layer(&t5, &bk, &wh, &c);
	assert(t5.px[8 * 40 + 12] == 0x00ffff);
	/* a 90 degree rotation about the layer's own centre (5, 5) at (20, 20) */
	struct fx_surface t6 = make(40, 40, 0x000000), bk2 = make(10, 4, 0), wh2 = make(10, 4, 0xffffff);
	for (int i = 0; i < 40; i++) { bk2.px[i] = 0xff0000; wh2.px[i] = 0xff0000; }
	memset(&c, 0, sizeof(c));
	c.opacity = 255; c.clip[2] = 40; c.clip[3] = 40;
	/* x = -v + 22, y = u + 15 : (u, v) -> rotated by 90 degrees */
	c.m[0] = 0; c.m[1] = 1; c.m[2] = -1; c.m[3] = 0; c.m[4] = 22; c.m[5] = 15;
	fx_composite_layer(&t6, &bk2, &wh2, &c);
	assert(t6.px[20 * 40 + 20] == 0xff0000);           /* inside the vertical bar */
	assert(t6.px[16 * 40 + 20] == 0xff0000);
	assert(t6.px[20 * 40 + 14] == 0x000000);           /* outside it */
	/* a rounded mask removes the corner */
	memset(&c, 0, sizeof(c));
	c.m[0] = 1; c.m[3] = 1; c.opacity = 255; c.clip[2] = 40; c.clip[3] = 40;
	c.has_mask = 1; c.mask = (struct fx_rrect) { 0, 0, 10, 10, { { 5, 5 }, { 5, 5 }, { 5, 5 }, { 5, 5 } } };
	struct fx_surface t7 = make(40, 40, 0x000000);
	free(bk.px); free(wh.px);
	layer(&bk, &wh, 10, 10, 255, 0, 0, 255);
	fx_composite_layer(&t7, &bk, &wh, &c);
	assert(t7.px[0] == 0x000000 && t7.px[5 * 40 + 5] == 0xff0000);
	/* a singular matrix draws nothing and says so */
	memset(&c, 0, sizeof(c));
	c.opacity = 255; c.clip[2] = 40; c.clip[3] = 40;
	assert(fx_composite_layer(&t7, &bk, &wh, &c) == -1);
	free(bk.px); free(wh.px); free(bk2.px); free(wh2.px);
	free(t.px); free(t2.px); free(t3.px); free(t4.px); free(t5.px); free(t6.px); free(t7.px);
	printf("PASS composition: offset, opacity, alpha recovery, grayscale, invert, rotation, mask, singular\n");
}

int main(void)
{
	test_rrect();
	test_shadow();
	test_composite();
	return 0;
}
